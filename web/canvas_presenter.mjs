const vertexSource = `#version 300 es
uniform mat2 pictureRotation;
out vec2 texturePosition;
void main() {
  vec2 corner = vec2(float(gl_VertexID & 1), float(gl_VertexID >> 1));
  gl_Position = vec4(corner * 2.0 - 1.0, 0.0, 1.0);
  vec2 upright = vec2(corner.x, 1.0 - corner.y);
  texturePosition = (upright - 0.5) * pictureRotation + 0.5;
}`;

const fragmentSource = `#version 300 es
precision highp float;
uniform sampler2D frameTexture;
in vec2 texturePosition;
out vec4 colour;
void main() {
  colour = texture(frameTexture, texturePosition);
}`;

function compileShader(gl, type, source) {
  const shader = gl.createShader(type);
  if (!shader) return null;
  gl.shaderSource(shader, source);
  gl.compileShader(shader);
  if (gl.getShaderParameter(shader, gl.COMPILE_STATUS)) return shader;
  gl.deleteShader(shader);
  return null;
}

function createResources(gl) {
  const vertex = compileShader(gl, gl.VERTEX_SHADER, vertexSource);
  const fragment = compileShader(gl, gl.FRAGMENT_SHADER, fragmentSource);
  let program = null;
  if (vertex && fragment) {
    program = gl.createProgram();
    if (program) {
      gl.attachShader(program, vertex);
      gl.attachShader(program, fragment);
      gl.linkProgram(program);
    }
  }
  if (vertex) gl.deleteShader(vertex);
  if (fragment) gl.deleteShader(fragment);
  if (!program) return null;
  const texture = gl.getProgramParameter(program, gl.LINK_STATUS) ? gl.createTexture() : null;
  if (!texture) {
    gl.deleteProgram(program);
    return null;
  }
  gl.bindTexture(gl.TEXTURE_2D, texture);
  gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.LINEAR);
  gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.LINEAR);
  gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE);
  gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);
  return { program, texture, rotation: gl.getUniformLocation(program, "pictureRotation") };
}

export const videoFits = Object.freeze(["contain", "cover", "stretch"]);

const FRAME_EVENT = "luxframedrawn";
const FRAMES_ATTRIBUTE = "data-lux-frames";
const BACKDROP_ATTRIBUTE = "data-lux-backdrop";
const BACKDROP_EVENT = "luxbackdropchange";

const rotations = {
  0: [1, 0, 0, 1],
  90: [0, 1, -1, 0],
  180: [-1, 0, 0, -1],
  270: [0, -1, 1, 0],
};

function place(width, height, displayWidth, displayHeight, mode) {
  if (mode === "stretch") return { x: 0, y: 0, width, height };
  const choose = mode === "cover" ? Math.max : Math.min;
  const scale = choose(width / displayWidth, height / displayHeight);
  const fittedWidth = Math.max(1, Math.round(displayWidth * scale));
  const fittedHeight = Math.max(1, Math.round(displayHeight * scale));
  return {
    x: Math.floor((width - fittedWidth) / 2),
    y: Math.floor((height - fittedHeight) / 2),
    width: fittedWidth,
    height: fittedHeight,
  };
}

function devicePixels(cssPixels, ratio) {
  return Number.isFinite(cssPixels) && cssPixels > 0 ? Math.round(cssPixels * ratio) : 0;
}

function median(intervals) {
  if (intervals.length === 0) return 0;
  const sorted = [...intervals].sort((a, b) => a - b);
  return (sorted[Math.floor((sorted.length - 1) / 2)] + sorted[Math.floor(sorted.length / 2)]) / 2;
}

export class CanvasPresenter {
  #canvas;
  #video;
  #previousVisibility = null;
  #frameRegistry;
  #onTick;
  #onRestored;
  #requestFrame;
  #cancelFrame;
  #ResizeObserver;
  #pixelRatio;
  #observer = null;
  #cssBox = null;
  #gl = null;
  #context2d = null;
  #resources = null;
  #running = false;
  #pendingFrame = null;
  #lastTimestamp = null;
  #intervals = [];
  #fit = "contain";
  #placed = null;
  #fill = Object.freeze({ red: 0, green: 0, blue: 0, alpha: 255 });

  constructor({
    canvas, video, frameRegistry, onTick, onRestored,
    requestAnimationFrame = globalThis.requestAnimationFrame?.bind(globalThis),
    cancelAnimationFrame = globalThis.cancelAnimationFrame?.bind(globalThis),
    ResizeObserver = globalThis.ResizeObserver,
    devicePixelRatio = () => globalThis.devicePixelRatio,
  }) {
    this.#canvas = canvas;
    this.#video = video;
    this.#frameRegistry = frameRegistry;
    this.#onTick = onTick;
    this.#onRestored = onRestored;
    this.#requestFrame = requestAnimationFrame;
    this.#cancelFrame = cancelAnimationFrame;
    this.#ResizeObserver = ResizeObserver;
    this.#pixelRatio = devicePixelRatio;
  }

  start() {
    if (this.#running || !this.#requestFrame || !this.#cancelFrame) return false;
    this.#gl = this.#canvas.getContext("webgl2", { alpha: true });
    if (this.#gl) {
      if (!this.#gl.isContextLost()) {
        this.#resources = createResources(this.#gl);
        if (!this.#resources) return false;
      }
      this.#canvas.addEventListener("webglcontextlost", this.#loseContext);
      this.#canvas.addEventListener("webglcontextrestored", this.#restoreContext);
      this.#canvas.addEventListener(BACKDROP_EVENT, this.#repaint);
    } else {
      this.#context2d = this.#canvas.getContext("2d", { alpha: true });
      if (!this.#context2d) return false;
    }
    if (this.#video) {
      this.#previousVisibility = { canvas: this.#canvas.hidden, video: this.#video.hidden };
      this.#canvas.hidden = false;
      this.#video.hidden = true;
    }
    this.#running = true;
    if (this.#ResizeObserver) {
      this.#observer = new this.#ResizeObserver(([entry]) => {
        if (entry && this.#running) this.#cssBox = entry.contentRect;
      });
      this.#observer.observe(this.#canvas);
    }
    this.#syncBackingStore();
    this.#pendingFrame = this.#requestFrame(this.#tick);
    return true;
  }

  stop() {
    if (!this.#running) return;
    this.#running = false;
    this.#cancelFrame(this.#pendingFrame);
    this.#pendingFrame = null;
    this.#lastTimestamp = null;
    this.#intervals = [];
    this.#observer?.disconnect();
    this.#observer = null;
    this.#cssBox = null;
    if (this.#gl) {
      this.#canvas.removeEventListener("webglcontextlost", this.#loseContext);
      this.#canvas.removeEventListener("webglcontextrestored", this.#restoreContext);
      this.#canvas.removeEventListener(BACKDROP_EVENT, this.#repaint);
      if (this.#resources) {
        this.#gl.deleteTexture(this.#resources.texture);
        this.#gl.deleteProgram(this.#resources.program);
      }
    }
    this.#resources = null;
    this.#context2d = null;
    this.#gl = null;
    this.#placed = null;
    delete this.#canvas.luxPicture;
    if (this.#previousVisibility !== null) {
      this.#canvas.hidden = this.#previousVisibility.canvas;
      this.#video.hidden = this.#previousVisibility.video;
      this.#previousVisibility = null;
    }
  }

  displayBox() {
    const box = this.#cssBox ?? this.#canvas.getBoundingClientRect();
    const ratio = this.#pixelRatio();
    const scale = Number.isFinite(ratio) && ratio > 0 ? ratio : 1;
    return { width: devicePixels(box.width, scale), height: devicePixels(box.height, scale) };
  }

  setFit(mode) {
    this.#fit = videoFits.includes(mode) ? mode : "contain";
  }

  get fit() {
    return this.#fit;
  }

  setFill(packed) {
    const value = packed >>> 0;
    this.#fill = Object.freeze({
      red: value >>> 24,
      green: (value >>> 16) & 255,
      blue: (value >>> 8) & 255,
      alpha: value & 255,
    });
  }

  get fill() {
    return this.#fill;
  }

  draw(frameId, displayWidth, displayHeight, rotation = 0) {
    if (!this.#running || !Number.isFinite(displayWidth) || displayWidth <= 0
        || !Number.isFinite(displayHeight) || displayHeight <= 0) return false;
    const frame = this.#frameRegistry.get(frameId);
    if (!frame) return false;
    const { width, height } = this.#syncBackingStore();
    if (width === 0 || height === 0) return false;
    if (!Object.hasOwn(rotations, rotation)) return false;
    const transform = rotations[rotation];
    const swapsAxes = transform[0] === 0;
    const uprightWidth = swapsAxes ? displayHeight : displayWidth;
    const uprightHeight = swapsAxes ? displayWidth : displayHeight;
    const gl = this.#gl;
    try {
      if (gl) {
        if (!this.#resources || gl.isContextLost()) return false;
        const bufferWidth = gl.drawingBufferWidth;
        const bufferHeight = gl.drawingBufferHeight;
        if (bufferWidth === 0 || bufferHeight === 0) return false;
        gl.useProgram(this.#resources.program);
        gl.bindTexture(gl.TEXTURE_2D, this.#resources.texture);
        gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA, gl.RGBA, gl.UNSIGNED_BYTE, frame);
        if (gl.getError() !== gl.NO_ERROR) return false;
        gl.uniformMatrix2fv(this.#resources.rotation, false, transform);
        const fitted = place(bufferWidth, bufferHeight, uprightWidth, uprightHeight, this.#fit);
        this.#placed = [fitted.x, bufferHeight - fitted.y - fitted.height, fitted.width, fitted.height];
        this.#paint();
        if (gl.getError() !== gl.NO_ERROR) return false;
        this.#announce(frame, displayWidth, displayHeight, rotation);
        return true;
      }
      const fitted = place(width, height, uprightWidth, uprightHeight, this.#fit);
      this.#erase();
      const context = this.#context2d;
      if (rotation === 0) {
        context.drawImage(frame, fitted.x, fitted.y, fitted.width, fitted.height);
      } else {
        const sourceWidth = swapsAxes ? fitted.height : fitted.width;
        const sourceHeight = swapsAxes ? fitted.width : fitted.height;
        context.save();
        try {
          context.transform(...transform, fitted.x + fitted.width / 2, fitted.y + fitted.height / 2);
          context.drawImage(frame, -sourceWidth / 2, -sourceHeight / 2, sourceWidth, sourceHeight);
        } finally {
          context.restore();
        }
      }
      this.#announce(frame, displayWidth, displayHeight, rotation);
      return true;
    } catch {
      return false;
    }
  }

  clear() {
    if (!this.#running) return;
    this.#placed = null;
    this.#erase();
  }

  #paint() {
    this.#erase();
    this.#gl.viewport(...this.#placed);
    this.#gl.drawArrays(this.#gl.TRIANGLE_STRIP, 0, 4);
  }

  #erase() {
    const backdrop = this.#canvas.hasAttribute?.(BACKDROP_ATTRIBUTE) === true;
    const { red, green, blue, alpha } = this.#fill;
    if (this.#gl) {
      if (!this.#gl.isContextLost()) {
        const opacity = backdrop ? 0 : alpha / 255;
        this.#gl.clearColor(red / 255 * opacity, green / 255 * opacity, blue / 255 * opacity, backdrop ? 0 : 1);
        this.#gl.clear(this.#gl.COLOR_BUFFER_BIT);
      }
      return;
    }
    this.#context2d.clearRect(0, 0, this.#canvas.width, this.#canvas.height);
    if (backdrop) return;
    if (alpha < 255) {
      this.#context2d.fillStyle = "rgb(0, 0, 0)";
      this.#context2d.fillRect(0, 0, this.#canvas.width, this.#canvas.height);
    }
    this.#context2d.fillStyle = `rgba(${red}, ${green}, ${blue}, ${alpha / 255})`;
    this.#context2d.fillRect(0, 0, this.#canvas.width, this.#canvas.height);
  }

  #announce(frame, displayWidth, displayHeight, rotation) {
    const quarterTurn = rotation === 90 || rotation === 270;
    const width = quarterTurn ? displayHeight : displayWidth;
    const height = quarterTurn ? displayWidth : displayHeight;
    const picture = this.#canvas.luxPicture;
    if (picture?.width !== width || picture?.height !== height) {
      this.#canvas.luxPicture = { width, height };
      this.#canvas.dispatchEvent(new Event("resize"));
    }
    if (this.#canvas.hasAttribute?.(FRAMES_ATTRIBUTE) !== true) return;
    this.#canvas.dispatchEvent(new CustomEvent(FRAME_EVENT, { detail: { frame, displayWidth, displayHeight, rotation } }));
  }

  #syncBackingStore() {
    const { width, height } = this.displayBox();
    if (this.#canvas.width !== width) this.#canvas.width = width;
    if (this.#canvas.height !== height) this.#canvas.height = height;
    return { width, height };
  }

  #tick = (timestamp) => {
    if (!this.#running) return;
    this.#pendingFrame = this.#requestFrame(this.#tick);
    if (this.#lastTimestamp !== null && timestamp > this.#lastTimestamp) {
      this.#intervals.push(timestamp - this.#lastTimestamp);
      if (this.#intervals.length > 8) this.#intervals.shift();
    }
    this.#lastTimestamp = timestamp;
    this.#onTick(timestamp, median(this.#intervals));
  };

  #repaint = () => {
    if (!this.#running || !this.#placed || !this.#resources || this.#gl.isContextLost()) return;
    this.#gl.useProgram(this.#resources.program);
    this.#gl.bindTexture(this.#gl.TEXTURE_2D, this.#resources.texture);
    this.#paint();
  };

  #loseContext = (event) => {
    event.preventDefault();
    this.#resources = null;
    this.#placed = null;
  };

  #restoreContext = () => {
    this.#resources = createResources(this.#gl);
    if (this.#resources) this.#onRestored();
  };
}
