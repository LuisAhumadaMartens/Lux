const variants = {
  solid: { ambient: null, glass: false },
  ambient_small: { ambient: { width: 64, height: 36, blur: 24 }, glass: false },
  ambient_small_10hz: { ambient: { width: 64, height: 36, blur: 24, every: 6 }, glass: false },
  ambient_small_webgl: { ambient: { width: 64, height: 36, blur: 24, webgl: true }, glass: false },
  ambient_medium: { ambient: { width: 256, height: 144, blur: 32 }, glass: false },
  ambient_full: { ambient: { width: 1280, height: 720, blur: 48 }, glass: false },
  glass_dock: { ambient: null, glass: true },
  ambient_small_glass: { ambient: { width: 64, height: 36, blur: 24 }, glass: true },
};

function percentile(sorted, fraction) {
  if (sorted.length === 0) {
    return 0;
  }
  return sorted[Math.min(sorted.length - 1, Math.floor(sorted.length * fraction))];
}

function summarise(intervals) {
  const sorted = [...intervals].sort((a, b) => a - b);
  const total = intervals.reduce((sum, value) => sum + value, 0);
  const median = percentile(sorted, 0.5);
  return {
    frames: intervals.length,
    mean_ms: total / Math.max(1, intervals.length),
    median_ms: median,
    p95_ms: percentile(sorted, 0.95),
    max_ms: sorted.at(-1) ?? 0,
    long_frames: intervals.filter((value) => value > median * 1.5).length,
  };
}

function startSource(source) {
  const context = source.getContext("2d");
  let frame = 0;
  const paint = () => {
    frame += 1;
    const hue = frame % 360;
    const gradient = context.createLinearGradient(0, 0, source.width, source.height);
    gradient.addColorStop(0, `hsl(${hue} 80% 55%)`);
    gradient.addColorStop(0.5, `hsl(${(hue + 120) % 360} 70% 40%)`);
    gradient.addColorStop(1, `hsl(${(hue + 240) % 360} 80% 60%)`);
    context.fillStyle = gradient;
    context.fillRect(0, 0, source.width, source.height);
    for (let index = 0; index < 24; index += 1) {
      const x = (frame * (3 + index) + index * 97) % source.width;
      const y = (frame * (2 + (index % 5)) + index * 53) % source.height;
      context.fillStyle = `hsl(${(hue + index * 15) % 360} 90% ${30 + (index % 4) * 15}%)`;
      context.fillRect(x, y, 160, 90);
    }
    requestAnimationFrame(paint);
  };
  requestAnimationFrame(paint);
}

async function startVideo(video, source, media) {
  video.muted = true;
  if (media === null) {
    startSource(source);
    video.srcObject = source.captureStream(60);
  } else {
    video.loop = true;
    video.src = media;
  }
  await video.play();
  await new Promise((resolve) => {
    const check = () => {
      if (video.videoWidth > 0) {
        resolve();
      } else {
        requestAnimationFrame(check);
      }
    };
    check();
  });
}

function createCanvasPainter(canvas, video) {
  const context = canvas.getContext("2d");
  return () => context.drawImage(video, 0, 0, canvas.width, canvas.height);
}

function createWebGlPainter(canvas, video) {
  const gl = canvas.getContext("webgl", { alpha: false, antialias: false });
  if (gl === null) {
    return null;
  }
  const compile = (type, text) => {
    const shader = gl.createShader(type);
    gl.shaderSource(shader, text);
    gl.compileShader(shader);
    return shader;
  };
  const program = gl.createProgram();
  gl.attachShader(
    program,
    compile(
      gl.VERTEX_SHADER,
      "attribute vec2 p; varying vec2 uv; void main() { uv = vec2(p.x, -p.y) * 0.5 + 0.5; gl_Position = vec4(p, 0.0, 1.0); }",
    ),
  );
  gl.attachShader(
    program,
    compile(
      gl.FRAGMENT_SHADER,
      "precision mediump float; varying vec2 uv; uniform sampler2D s; void main() { gl_FragColor = texture2D(s, uv); }",
    ),
  );
  gl.linkProgram(program);
  gl.useProgram(program);
  gl.bindBuffer(gl.ARRAY_BUFFER, gl.createBuffer());
  gl.bufferData(gl.ARRAY_BUFFER, new Float32Array([-1, -1, 3, -1, -1, 3]), gl.STATIC_DRAW);
  const location = gl.getAttribLocation(program, "p");
  gl.enableVertexAttribArray(location);
  gl.vertexAttribPointer(location, 2, gl.FLOAT, false, 0, 0);
  gl.bindTexture(gl.TEXTURE_2D, gl.createTexture());
  gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.LINEAR);
  gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE);
  gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);
  gl.viewport(0, 0, canvas.width, canvas.height);
  return () => {
    gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA, gl.RGBA, gl.UNSIGNED_BYTE, video);
    gl.drawArrays(gl.TRIANGLES, 0, 3);
  };
}

async function measureVariant(name, seconds) {
  const variant = variants[name];
  const video = document.querySelector("#video");
  const dock = document.querySelector("#dock");
  document.querySelector("#ambient")?.remove();
  dock.classList.toggle("glass", variant.glass);
  let paint = null;
  const every = variant.ambient?.every ?? 1;
  if (variant.ambient !== null) {
    const ambient = document.createElement("canvas");
    ambient.id = "ambient";
    ambient.width = variant.ambient.width;
    ambient.height = variant.ambient.height;
    ambient.style.filter = `blur(${variant.ambient.blur}px) brightness(0.6) saturate(1.4)`;
    document.querySelector("#player").prepend(ambient);
    paint = variant.ambient.webgl ? createWebGlPainter(ambient, video) : createCanvasPainter(ambient, video);
    if (paint === null) {
      ambient.remove();
      return { variant: name, skipped: "WebGL context unavailable" };
    }
  }
  let ticks = 0;
  const intervals = [];
  let draws = 0;
  let drawTime = 0;
  let last = 0;
  const warmUpEnd = performance.now() + 1000;
  const end = warmUpEnd + seconds * 1000;
  await new Promise((resolve) => {
    const tick = (now) => {
      ticks += 1;
      if (paint !== null && ticks % every === 0) {
        const before = performance.now();
        paint();
        const after = performance.now();
        if (now >= warmUpEnd) {
          draws += 1;
          drawTime += after - before;
        }
      }
      if (now >= warmUpEnd && last !== 0) {
        intervals.push(now - last);
      }
      last = now;
      if (now >= end) {
        resolve();
        return;
      }
      requestAnimationFrame(tick);
    };
    requestAnimationFrame(tick);
  });
  return {
    variant: name,
    ...summarise(intervals),
    draw_calls: draws,
    draw_call_mean_ms: draws === 0 ? 0 : drawTime / draws,
  };
}

function rendererString() {
  const canvas = document.createElement("canvas");
  const gl = canvas.getContext("webgl");
  if (gl === null) {
    return "no webgl";
  }
  const extension = gl.getExtension("WEBGL_debug_renderer_info");
  if (extension === null) {
    return String(gl.getParameter(gl.RENDERER));
  }
  return String(gl.getParameter(extension.UNMASKED_RENDERER_WEBGL));
}

function themeSheetText(count, seed) {
  const lines = [];
  for (let index = 0; index < count; index += 1) {
    const lightness = 20 + ((index * 7 + seed * 13) % 70);
    const hue = (index * 11 + seed * 29) % 360;
    lines.push(`--lux-spike-${index}: oklch(${lightness}% 0.12 ${hue});`);
  }
  return `:host { ${lines.join(" ")} }`;
}

function measureThemeSwitch(properties, elements, rounds) {
  const host = document.createElement("div");
  document.body.append(host);
  const root = host.attachShadow({ mode: "open" });
  const structure = new CSSStyleSheet();
  const rules = [];
  for (let index = 0; index < elements; index += 1) {
    rules.push(
      `.item-${index} { color: var(--lux-spike-${index % properties}); ` +
        `background: var(--lux-spike-${(index * 3 + 1) % properties}); }`,
    );
  }
  structure.replaceSync(rules.join("\n"));
  const theme = new CSSStyleSheet();
  theme.replaceSync(themeSheetText(properties, 0));
  root.adoptedStyleSheets = [structure, theme];
  const nodes = [];
  for (let index = 0; index < elements; index += 1) {
    const node = document.createElement("span");
    node.className = `item-${index}`;
    node.textContent = "x";
    root.append(node);
    nodes.push(node);
  }
  const texts = [];
  for (let round = 0; round < rounds; round += 1) {
    texts.push(themeSheetText(properties, round + 1));
  }
  const first = getComputedStyle(nodes[0]).color;
  const before = performance.now();
  for (let round = 0; round < rounds; round += 1) {
    theme.replaceSync(texts[round]);
    for (const node of nodes) {
      void getComputedStyle(node).color;
    }
    void host.offsetWidth;
  }
  const after = performance.now();
  const last = getComputedStyle(nodes[0]).color;
  host.remove();
  return {
    properties,
    elements,
    rounds,
    switch_mean_ms: (after - before) / rounds,
    value_changed: first !== last,
  };
}

function measureJsonParse(bytes, rounds) {
  const tokens = {};
  let index = 0;
  let text = "{}";
  while (text.length < bytes) {
    tokens[`player.token_${index}`] = {
      $type: "color",
      $value: { colorSpace: "oklch", components: [0.662, 0.187, 249.8], alpha: 1 },
      $description: "Spike token used to size a theme document.",
    };
    index += 1;
    if (index % 16 === 0) {
      text = JSON.stringify(tokens);
    }
  }
  const before = performance.now();
  let checksum = 0;
  for (let round = 0; round < rounds; round += 1) {
    checksum += Object.keys(JSON.parse(text)).length;
  }
  const after = performance.now();
  return { bytes: text.length, tokens: index, rounds, parse_mean_ms: (after - before) / rounds, checksum };
}

async function checkContentSecurityPolicy() {
  const result = {};
  const host = document.createElement("div");
  document.body.append(host);
  const root = host.attachShadow({ mode: "open" });
  const probe = document.createElement("span");
  root.append(probe);
  try {
    const sheet = new CSSStyleSheet();
    sheet.replaceSync(":host { --lux-spike-probe: rgb(1, 2, 3); } span { color: var(--lux-spike-probe); }");
    root.adoptedStyleSheets = [sheet];
    result.constructed_sheet_applies = getComputedStyle(probe).color === "rgb(1, 2, 3)";
  } catch (error) {
    result.constructed_sheet_applies = false;
    result.constructed_sheet_error = String(error);
  }
  host.style.setProperty("--lux-spike-inline", "rgb(4, 5, 6)");
  result.cssom_set_property_applies =
    getComputedStyle(host).getPropertyValue("--lux-spike-inline").trim() === "rgb(4, 5, 6)";
  const attribute = document.createElement("span");
  attribute.setAttribute("style", "color: rgb(7, 8, 9)");
  root.append(attribute);
  result.style_attribute_applies = getComputedStyle(attribute).color === "rgb(7, 8, 9)";
  const element = document.createElement("style");
  element.textContent = "span.blocked { color: rgb(10, 11, 12); }";
  root.append(element);
  const styled = document.createElement("span");
  styled.className = "blocked";
  root.append(styled);
  result.style_element_applies = getComputedStyle(styled).color === "rgb(10, 11, 12)";
  const svg = document.createElementNS("http://www.w3.org/2000/svg", "svg");
  svg.setAttribute("viewBox", "0 0 24 24");
  svg.setAttribute("width", "24");
  svg.setAttribute("height", "24");
  const path = document.createElementNS("http://www.w3.org/2000/svg", "path");
  path.setAttribute("d", "M8 5 L19 12 L8 19 Z");
  path.setAttribute("fill", "currentColor");
  svg.append(path);
  root.append(svg);
  result.dom_svg_path_renders = path.getBBox().width === 11 && path.getTotalLength() > 0;
  result.data_url_image_loads = await new Promise((resolve) => {
    const image = new Image();
    image.onload = () => resolve(true);
    image.onerror = () => resolve(false);
    image.src =
      "data:image/svg+xml,%3Csvg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24'%3E%3Cpath d='M8 5L19 12L8 19Z'/%3E%3C/svg%3E";
  });
  host.remove();
  return result;
}

async function run(options) {
  const source = document.querySelector("#source");
  const video = document.querySelector("#video");
  await startVideo(video, source, options.media);
  const frames = [];
  for (const name of options.variants) {
    frames.push(await measureVariant(name, options.seconds));
  }
  return {
    user_agent: navigator.userAgent,
    renderer: rendererString(),
    device_pixel_ratio: devicePixelRatio,
    viewport: [innerWidth, innerHeight],
    video: [video.videoWidth, video.videoHeight],
    media: options.media ?? "canvas capture stream",
    frames,
    theme_switch: measureThemeSwitch(400, 200, 50),
    json_parse: measureJsonParse(64 * 1024, 200),
    content_security_policy: await checkContentSecurityPolicy(),
  };
}

globalThis.luxAmbientSpike = { run, variants: Object.keys(variants) };
