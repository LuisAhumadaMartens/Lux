export const AMBIENT_MAX_EDGE = 256;
export const AMBIENT_SAMPLE_INTERVAL_MS = 100;
export const AMBIENT_CROSS_FADE_MS = 100;
export const AMBIENT_FADE_IN_MS = 200;
export const AMBIENT_MAX_BLUR_PERCENT = 25;
export const AMBIENT_SETTLE_MS = 1000;
export const AMBIENT_FRAME_EVENT = "luxframedrawn";
export const AMBIENT_BACKDROP_EVENT = "luxbackdropchange";

const configIntervalMs = 500;
const slotCount = 2;
const maxBlurSigma = 4;
const blurTaps = 12;
const lowMemoryGib = 1;
const mediaQueries = Object.freeze({
  reducedMotion: "(prefers-reduced-motion: reduce)",
  reducedTransparency: "(prefers-reduced-transparency: reduce)",
  moreContrast: "(prefers-contrast: more)",
  forcedColours: "(forced-colors: active)",
});

function positive(value) {
  return Number.isFinite(value) && value > 0;
}

export function ambientWorkingSize(box) {
  const width = Math.floor(box.width);
  const height = Math.floor(box.height);
  if (!positive(width) || !positive(height)) return { width: 0, height: 0 };
  const divisor = Math.max(width, height, AMBIENT_MAX_EDGE);
  const scale = (side) => Math.max(1, Math.floor(side * AMBIENT_MAX_EDGE / divisor));
  return { width: scale(width), height: scale(height) };
}

export function ambientBlurRadius(box, working, percent) {
  if (!positive(box.width) || !positive(box.height) || !positive(percent)) return { x: 0, y: 0 };
  const radius = Math.min(box.width, box.height) * Math.min(percent, AMBIENT_MAX_BLUR_PERCENT) / 100;
  return { x: radius * working.width / box.width, y: radius * working.height / box.height };
}

export function ambientFilterBlur(name, filters) {
  if (typeof name !== "string" || name === "") return 0;
  const operations = filters !== null && typeof filters === "object" && Object.hasOwn(filters, name)
    ? filters[name]?.operations : undefined;
  if (!Array.isArray(operations)) return null;
  let percent = 0;
  for (const operation of operations) {
    if (operation?.op !== "blur" || operation.radius_px !== undefined) return null;
    percent = Number.isFinite(operation.radius_percent) ? operation.radius_percent : 0;
  }
  return Math.min(Math.max(percent, 0), AMBIENT_MAX_BLUR_PERCENT);
}

export function ambientExposed(box, picture, fit) {
  if (!positive(box.width) || !positive(box.height) || !positive(picture.width) || !positive(picture.height)) {
    return false;
  }
  if (fit === "cover" || fit === "stretch") return false;
  const scale = Math.min(box.width / picture.width, box.height / picture.height);
  return box.width - picture.width * scale >= 1 || box.height - picture.height * scale >= 1;
}

export function ambientCrop(box, picture) {
  const scale = Math.max(box.width / picture.width, box.height / picture.height);
  const width = box.width / (picture.width * scale);
  const height = box.height / (picture.height * scale);
  return { x: (1 - width) / 2, y: (1 - height) / 2, width, height };
}

export class AmbientSchedule {
  #source = null;
  #disabled = false;
  #stale = false;
  #working = { width: 0, height: 0 };
  #older = null;
  #newest = null;
  #sampledAt = 0;
  #fadeAt = 0;

  get sampled() {
    return this.#newest !== null;
  }

  get disabled() {
    return this.#disabled;
  }

  advance({ requested, source, newFrame, canSample, box, now }) {
    if (source !== this.#source) {
      this.discard();
      this.#source = source;
      this.#disabled = false;
    }
    const working = ambientWorkingSize(box);
    if (!requested || this.#disabled || working.width === 0) {
      this.discard();
      return null;
    }
    if (working.width !== this.#working.width || working.height !== this.#working.height) {
      this.discard();
      this.#working = working;
    }
    if (newFrame) this.#stale = true;
    const duration = () => (this.#older === null ? AMBIENT_FADE_IN_MS : AMBIENT_CROSS_FADE_MS);
    const fading = this.#newest !== null && now - this.#fadeAt < duration();
    let sample = null;
    if (canSample) {
      if (this.#newest === null) {
        sample = 0;
      } else if (this.#stale && !fading && now - this.#sampledAt >= AMBIENT_SAMPLE_INTERVAL_MS) {
        this.#older = this.#newest;
        sample = (this.#newest + 1) % slotCount;
      }
    }
    if (sample !== null) {
      this.#newest = sample;
      this.#stale = false;
      this.#sampledAt = now;
      this.#fadeAt = now;
    }
    if (this.#newest === null) {
      return { working, sample, under: null, over: null, overOpacity: 0, fading: false };
    }
    const overOpacity = Math.min(Math.max((now - this.#fadeAt) / duration(), 0), 1);
    if (overOpacity >= 1 && this.#older !== null) {
      this.#older = null;
      this.#fadeAt = now - AMBIENT_FADE_IN_MS;
    }
    return { working, sample, under: this.#older, over: this.#newest, overOpacity, fading: overOpacity < 1 };
  }

  disable() {
    this.#disabled = true;
    this.discard();
  }

  discard() {
    this.#older = null;
    this.#newest = null;
    this.#stale = false;
    this.#working = { width: 0, height: 0 };
  }
}

const vertexSource = `#version 300 es
uniform vec4 crop;
uniform bool flipped;
out vec2 position;
void main() {
  vec2 corner = vec2(float(gl_VertexID & 1), float(gl_VertexID >> 1));
  gl_Position = vec4(corner * 2.0 - 1.0, 0.0, 1.0);
  vec2 oriented = flipped ? vec2(corner.x, 1.0 - corner.y) : corner;
  position = crop.xy + oriented * crop.zw;
}`;

const fragmentSource = `#version 300 es
precision highp float;
uniform sampler2D image;
uniform vec2 direction;
uniform float sigma;
uniform float opacity;
in vec2 position;
out vec4 colour;
void main() {
  vec3 total = texture(image, position).rgb;
  float weights = 1.0;
  if (sigma > 0.0) {
    for (int tap = 1; tap <= ${blurTaps}; ++tap) {
      float offset = float(tap);
      float weight = exp(-0.5 * offset * offset / (sigma * sigma));
      total += weight * (texture(image, position + direction * offset).rgb
          + texture(image, position - direction * offset).rgb);
      weights += 2.0 * weight;
    }
  }
  colour = vec4(total / weights * opacity, opacity);
}`;

function compile(gl, type, source) {
  const shader = gl.createShader(type);
  if (!shader) return null;
  gl.shaderSource(shader, source);
  gl.compileShader(shader);
  if (gl.getShaderParameter(shader, gl.COMPILE_STATUS)) return shader;
  gl.deleteShader(shader);
  return null;
}

function createProgram(gl) {
  const vertex = compile(gl, gl.VERTEX_SHADER, vertexSource);
  const fragment = compile(gl, gl.FRAGMENT_SHADER, fragmentSource);
  const program = vertex && fragment ? gl.createProgram() : null;
  if (program) {
    gl.attachShader(program, vertex);
    gl.attachShader(program, fragment);
    gl.linkProgram(program);
  }
  if (vertex) gl.deleteShader(vertex);
  if (fragment) gl.deleteShader(fragment);
  if (program && gl.getProgramParameter(program, gl.LINK_STATUS)) return program;
  if (program) gl.deleteProgram(program);
  return null;
}

function createTexture(gl) {
  const texture = gl.createTexture();
  gl.bindTexture(gl.TEXTURE_2D, texture);
  gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.LINEAR);
  gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.LINEAR);
  gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE);
  gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);
  return texture;
}

function createTarget(gl, width, height) {
  const texture = createTexture(gl);
  gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA8, width, height, 0, gl.RGBA, gl.UNSIGNED_BYTE, null);
  const framebuffer = gl.createFramebuffer();
  gl.bindFramebuffer(gl.FRAMEBUFFER, framebuffer);
  gl.framebufferTexture2D(gl.FRAMEBUFFER, gl.COLOR_ATTACHMENT0, gl.TEXTURE_2D, texture, 0);
  return { texture, framebuffer, width, height };
}

export function ambientBlurPlan(working, radius) {
  const sizes = [{ width: working.width, height: working.height }];
  let sigma = { x: radius.x, y: radius.y };
  while (Math.max(sigma.x, sigma.y) > maxBlurSigma) {
    const last = sizes.at(-1);
    const next = { width: Math.max(1, Math.floor(last.width / 2)), height: Math.max(1, Math.floor(last.height / 2)) };
    if (next.width === last.width && next.height === last.height) break;
    sigma = { x: sigma.x * next.width / last.width, y: sigma.y * next.height / last.height };
    sizes.push(next);
  }
  return { sizes, sigma };
}

export class AmbientRenderer {
  #canvas;
  #gl = null;
  #resources = null;
  #onRestored;

  constructor(canvas, onRestored = () => {}) {
    this.#canvas = canvas;
    this.#onRestored = onRestored;
    this.#gl = canvas.getContext("webgl2", {
      alpha: true, premultipliedAlpha: true, antialias: false, depth: false, stencil: false,
      powerPreference: "low-power",
    });
    if (!this.#gl) return;
    canvas.addEventListener("webglcontextlost", this.#lose);
    canvas.addEventListener("webglcontextrestored", this.#restore);
    this.#create();
  }

  get available() {
    return this.#resources !== null && !this.#gl.isContextLost();
  }

  get supported() {
    return this.#gl !== null;
  }

  sample(slot, source, { working, crop, radius }) {
    if (!this.available) return false;
    const gl = this.#gl;
    const resources = this.#resources;
    try {
      gl.bindTexture(gl.TEXTURE_2D, resources.upload);
      gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA, gl.RGBA, gl.UNSIGNED_BYTE, source);
      if (gl.getError() !== gl.NO_ERROR) return false;
    } catch {
      return false;
    }
    const { sizes, sigma } = ambientBlurPlan(working, radius);
    this.#retireScratch(working);
    gl.useProgram(resources.program);
    gl.disable(gl.BLEND);
    let target = this.#scratch(sizes[0], "a");
    this.#draw(target, resources.upload, { crop: [crop.x, crop.y, crop.width, crop.height] });
    for (const size of sizes.slice(1)) {
      const next = this.#scratch(size, "a");
      this.#draw(next, target.texture, {});
      target = next;
    }
    const last = sizes.at(-1);
    const across = this.#scratch(last, "b");
    this.#draw(across, target.texture, { sigma: sigma.x, direction: [1 / last.width, 0] });
    let held = resources.slots[slot];
    if (held === null || held.width !== last.width || held.height !== last.height) {
      this.#release(held);
      held = createTarget(gl, last.width, last.height);
      resources.slots[slot] = held;
    }
    this.#draw(held, across.texture, { sigma: sigma.y, direction: [0, 1 / last.height] });
    return gl.getError() === gl.NO_ERROR;
  }

  composite({ working, under, over, overOpacity }) {
    if (!this.available) return false;
    const gl = this.#gl;
    const resources = this.#resources;
    if (this.#canvas.width !== working.width) this.#canvas.width = working.width;
    if (this.#canvas.height !== working.height) this.#canvas.height = working.height;
    gl.useProgram(resources.program);
    gl.bindFramebuffer(gl.FRAMEBUFFER, null);
    gl.viewport(0, 0, working.width, working.height);
    gl.clearColor(0, 0, 0, 0);
    gl.clear(gl.COLOR_BUFFER_BIT);
    gl.enable(gl.BLEND);
    gl.blendFunc(gl.ONE, gl.ONE_MINUS_SRC_ALPHA);
    for (const [slot, opacity] of [[under, 1], [over, overOpacity]]) {
      if (slot === null || resources.slots[slot] === null || opacity <= 0) continue;
      this.#apply(resources.slots[slot].texture, { opacity, flipped: true });
    }
    return gl.getError() === gl.NO_ERROR;
  }

  dispose() {
    if (!this.#gl) return;
    this.#canvas.removeEventListener("webglcontextlost", this.#lose);
    this.#canvas.removeEventListener("webglcontextrestored", this.#restore);
    const resources = this.#resources;
    this.#resources = null;
    if (resources) {
      resources.slots.forEach((target) => this.#release(target));
      resources.scratch.forEach((target) => this.#release(target));
      this.#gl.deleteTexture(resources.upload);
      this.#gl.deleteProgram(resources.program);
    }
    this.#gl.getExtension("WEBGL_lose_context")?.loseContext();
    this.#gl = null;
  }

  #create() {
    const gl = this.#gl;
    if (gl.isContextLost()) return;
    const program = createProgram(gl);
    if (!program) return;
    const uniform = (name) => gl.getUniformLocation(program, name);
    this.#resources = {
      program,
      upload: createTexture(gl),
      slots: new Array(slotCount).fill(null),
      scratch: new Map(),
      scratchFor: "",
      uniforms: {
        crop: uniform("crop"), flipped: uniform("flipped"), direction: uniform("direction"),
        sigma: uniform("sigma"), opacity: uniform("opacity"),
      },
    };
  }

  #retireScratch(working) {
    const size = `${working.width}x${working.height}`;
    const resources = this.#resources;
    if (resources.scratchFor === size) return;
    resources.scratch.forEach((target) => this.#release(target));
    resources.scratch.clear();
    resources.scratchFor = size;
  }

  #scratch(size, role) {
    const key = `${role}${size.width}x${size.height}`;
    let target = this.#resources.scratch.get(key);
    if (target === undefined) {
      target = createTarget(this.#gl, size.width, size.height);
      this.#resources.scratch.set(key, target);
    }
    return target;
  }

  #draw(target, texture, options) {
    const gl = this.#gl;
    gl.bindFramebuffer(gl.FRAMEBUFFER, target.framebuffer);
    gl.viewport(0, 0, target.width, target.height);
    this.#apply(texture, options);
  }

  #apply(texture, { crop = [0, 0, 1, 1], flipped = false, direction = [0, 0], sigma = 0, opacity = 1 }) {
    const gl = this.#gl;
    const { uniforms } = this.#resources;
    gl.bindTexture(gl.TEXTURE_2D, texture);
    gl.uniform4f(uniforms.crop, ...crop);
    gl.uniform1i(uniforms.flipped, flipped ? 1 : 0);
    gl.uniform2f(uniforms.direction, ...direction);
    gl.uniform1f(uniforms.sigma, sigma);
    gl.uniform1f(uniforms.opacity, opacity);
    gl.drawArrays(gl.TRIANGLE_STRIP, 0, 4);
  }

  #release(target) {
    if (!target) return;
    this.#gl.deleteFramebuffer(target.framebuffer);
    this.#gl.deleteTexture(target.texture);
  }

  #lose = (event) => {
    event.preventDefault();
    this.#resources = null;
  };

  #restore = () => {
    this.#create();
    this.#onRestored();
  };
}

const canvasStyle = Object.freeze({
  position: "absolute",
  inset: "0",
  width: "100%",
  height: "100%",
  "object-fit": "fill",
  "pointer-events": "none",
});

export class AmbientFill {
  #surface;
  #video;
  #picture;
  #host;
  #environment;
  #schedule = new AmbientSchedule();
  #canvas = null;
  #renderer = null;
  #requested = false;
  #load = 0;
  #encrypted = false;
  #pendingFrame = null;
  #queries = [];
  #resizeObserver = null;
  #box = null;
  #pressure = null;
  #pressured = false;
  #config = { blur: 0, reduced: false, lowMemory: false };
  #configAt = null;
  #mediaTime = null;
  #dropped = null;
  #dimensions = null;
  #held = null;
  #listeners = [];
  #shown = false;

  constructor({ surface, video, picture, setting, filters, playing, droppedFrames, fit }, environment = {}) {
    this.#surface = surface;
    this.#video = video;
    this.#picture = picture;
    this.#host = { setting, filters, playing, droppedFrames, fit };
    this.#environment = {
      document: globalThis.document,
      matchMedia: globalThis.matchMedia?.bind(globalThis),
      requestAnimationFrame: globalThis.requestAnimationFrame?.bind(globalThis),
      cancelAnimationFrame: globalThis.cancelAnimationFrame?.bind(globalThis),
      ResizeObserver: globalThis.ResizeObserver,
      PressureObserver: globalThis.PressureObserver,
      devicePixelRatio: () => globalThis.devicePixelRatio,
      deviceMemory: () => globalThis.navigator?.deviceMemory,
      now: () => globalThis.performance.now(),
      createRenderer: (canvas, restored) => new AmbientRenderer(canvas, restored),
      ...environment,
    };
    this.#listen(video, "encrypted", () => {
      this.#encrypted = true;
      this.#evaluate();
    });
    this.#listen(video, "emptied", () => {
      this.#encrypted = false;
      this.newLoad();
    });
    for (const type of ["loadeddata", "seeked", "playing", "resize"]) {
      this.#listen(video, type, () => this.refresh());
    }
    this.#listen(video, "seeking", () => this.#settle());
    this.#listen(picture, AMBIENT_FRAME_EVENT, (event) => this.#evaluate(event.detail));
  }

  get canvas() {
    return this.#canvas;
  }

  get shown() {
    return this.#shown;
  }

  setRequested(requested) {
    const next = requested === true && this.#attach();
    if (next === this.#requested) {
      if (next) this.refresh();
      return;
    }
    this.#requested = next;
    if (next) {
      this.#observe();
      this.#picture.setAttribute("data-lux-frames", "");
      this.#settle();
      this.refresh();
      return;
    }
    this.#release();
  }

  refresh() {
    if (!this.#requested) return;
    this.#configAt = null;
    this.#evaluate();
  }

  newLoad() {
    this.#load += 1;
    this.#mediaTime = null;
    this.#dimensions = null;
    this.#drop();
    this.#settle();
    if (this.#requested) this.#evaluate();
  }

  dispose() {
    this.setRequested(false);
    for (const [target, type, listener] of this.#listeners) {
      target.removeEventListener(type, listener);
    }
    this.#listeners = [];
  }

  #listen(target, type, listener) {
    target.addEventListener(type, listener);
    this.#listeners.push([target, type, listener]);
  }

  #attach() {
    if (this.#renderer !== null) return this.#renderer.supported;
    const canvas = this.#environment.document.createElement("canvas");
    canvas.setAttribute("part", "ambient");
    canvas.setAttribute("aria-hidden", "true");
    canvas.hidden = true;
    for (const [property, value] of Object.entries(canvasStyle)) {
      canvas.style.setProperty(property, value);
    }
    const renderer = this.#environment.createRenderer(canvas, () => this.refresh());
    if (!renderer.supported) return false;
    this.#surface.prepend(canvas);
    this.#canvas = canvas;
    this.#renderer = renderer;
    return true;
  }

  #observe() {
    const { document, matchMedia, ResizeObserver, PressureObserver } = this.#environment;
    document.addEventListener("visibilitychange", this.#visibilityChanged);
    this.#queries = Object.values(mediaQueries).map((query) => {
      const list = matchMedia?.(query) ?? null;
      const listener = () => this.refresh();
      list?.addEventListener?.("change", listener);
      return { list, listener };
    });
    if (ResizeObserver) {
      this.#resizeObserver = new ResizeObserver(([entry]) => {
        if (entry) {
          this.#box = entry.contentRect;
          this.refresh();
        }
      });
      this.#resizeObserver.observe(this.#surface);
    }
    if (PressureObserver) {
      this.#pressure = new PressureObserver((records) => {
        const state = records.at(-1)?.state;
        this.#pressured = state === "serious" || state === "critical";
        this.refresh();
      });
      Promise.resolve(this.#pressure.observe("cpu", { sampleInterval: 1000 })).catch(() => {});
    }
  }

  #release() {
    this.#cancel();
    this.#environment.document.removeEventListener("visibilitychange", this.#visibilityChanged);
    for (const { list, listener } of this.#queries) {
      list?.removeEventListener?.("change", listener);
    }
    this.#queries = [];
    this.#resizeObserver?.disconnect();
    this.#resizeObserver = null;
    this.#box = null;
    this.#pressure?.disconnect();
    this.#pressure = null;
    this.#pressured = false;
    this.#schedule.discard();
    this.#drop();
    this.#picture.removeAttribute("data-lux-frames");
    this.#hide();
  }

  #settle() {
    this.#dropped = null;
  }

  #visibilityChanged = () => this.#settle();

  #configure(now) {
    if (this.#configAt !== null && now - this.#configAt < configIntervalMs) return;
    this.#configAt = now;
    const { setting, filters } = this.#host;
    const profile = setting("perf.profile");
    const memory = this.#environment.deviceMemory();
    const name = setting("ui.video.fill.filter");
    this.#config = {
      blur: ambientFilterBlur(name, typeof name === "string" && name !== "" ? filters() : undefined),
      reduced: setting("ui.motion.reduce") === "always",
      lowMemory: profile === "low_memory"
        || ((profile === undefined || profile === "auto") && positive(memory) && memory <= lowMemoryGib),
    };
  }

  #allowed() {
    const { blur, reduced, lowMemory } = this.#config;
    return blur !== null && !reduced && !lowMemory && !this.#pressured && !this.#encrypted
      && !this.#video.mediaKeys
      && !Object.values(mediaQueries).some((query) => this.#environment.matchMedia?.(query).matches === true);
  }

  #size() {
    const box = this.#box ?? this.#surface.getBoundingClientRect();
    const ratio = this.#environment.devicePixelRatio();
    const scale = positive(ratio) ? ratio : 1;
    return { width: Math.round(box.width * scale), height: Math.round(box.height * scale) };
  }

  #source(frame) {
    if (frame) {
      return { image: frame.frame, width: frame.displayWidth, height: frame.displayHeight, newFrame: true };
    }
    const video = this.#video;
    if (video.hidden) return this.#held === null ? null : { ...this.#held, newFrame: false };
    const ready = video.readyState >= 2 && !video.seeking;
    return {
      image: ready ? video : null,
      width: video.videoWidth,
      height: video.videoHeight,
      newFrame: ready && video.currentTime !== this.#mediaTime,
    };
  }

  #watchDroppedFrames(now, playing) {
    if (!playing || !this.#schedule.sampled) {
      this.#dropped = null;
      return;
    }
    if (this.#dropped !== null && now - this.#dropped.checkedAt < AMBIENT_SAMPLE_INTERVAL_MS) return;
    const reported = this.#host.droppedFrames();
    if (typeof reported !== "number" && typeof reported !== "bigint") return;
    const count = Number(reported);
    const settledAt = this.#dropped?.settledAt ?? now + AMBIENT_SETTLE_MS;
    if (this.#dropped !== null && now >= settledAt && count > this.#dropped.count) {
      this.#schedule.disable();
    }
    this.#dropped = { count, checkedAt: now, settledAt };
  }

  #evaluate(frame = null) {
    if (!this.#requested) return;
    const now = this.#environment.now();
    this.#configure(now);
    const playing = this.#host.playing();
    this.#watchDroppedFrames(now, playing);
    const source = this.#source(frame);
    const box = this.#size();
    const picture = source ?? this.#dimensions ?? { width: 0, height: 0 };
    if (source !== null) this.#dimensions = { width: source.width, height: source.height };
    const requested = this.#allowed() && ambientExposed(box, picture, this.#host.fit());
    const plan = this.#schedule.advance({
      requested,
      source: this.#load,
      newFrame: source?.newFrame === true,
      canSample: source !== null && source.image !== null && this.#renderer.available,
      box,
      now,
    });
    if (plan === null || !this.#renderer.available) {
      if (!this.#renderer.available) this.#schedule.discard();
      this.#hide();
    } else {
      this.#present(plan, source, box);
    }
    this.#retain(frame, plan);
    if (requested && !this.#schedule.disabled && (playing || plan?.fading === true || this.#held !== null)) {
      this.#request();
    } else {
      this.#cancel();
    }
  }

  #retain(frame, plan) {
    if (plan === null || this.#schedule.disabled || plan.sample !== null) {
      this.#drop();
      return;
    }
    if (!frame) return;
    this.#drop();
    const image = frame.frame.clone?.();
    if (image) this.#held = { image, width: frame.displayWidth, height: frame.displayHeight };
  }

  #drop() {
    this.#held?.image.close();
    this.#held = null;
  }

  #present(plan, source, box) {
    if (plan.sample !== null) {
      const sampled = this.#renderer.sample(plan.sample, source.image, {
        working: plan.working,
        crop: ambientCrop(box, source),
        radius: ambientBlurRadius(box, plan.working, this.#config.blur),
      });
      if (!sampled) {
        this.#schedule.disable();
        this.#hide();
        return;
      }
      if (source.image === this.#video) this.#mediaTime = this.#video.currentTime;
    }
    if (plan.over === null) {
      this.#hide();
      return;
    }
    if (!this.#renderer.composite(plan)) {
      this.#schedule.disable();
      this.#hide();
      return;
    }
    this.#canvas.hidden = false;
    this.#setShown(true);
  }

  #hide() {
    if (this.#canvas !== null) this.#canvas.hidden = true;
    this.#setShown(false);
  }

  #setShown(shown) {
    if (shown === this.#shown) return;
    this.#shown = shown;
    if (shown) this.#picture.setAttribute("data-lux-backdrop", "");
    else this.#picture.removeAttribute("data-lux-backdrop");
    this.#picture.dispatchEvent(new Event(AMBIENT_BACKDROP_EVENT));
  }

  #request() {
    if (this.#pendingFrame !== null) return;
    this.#pendingFrame = this.#environment.requestAnimationFrame(() => {
      this.#pendingFrame = null;
      this.#evaluate();
    });
  }

  #cancel() {
    if (this.#pendingFrame === null) return;
    this.#environment.cancelAnimationFrame(this.#pendingFrame);
    this.#pendingFrame = null;
  }
}
