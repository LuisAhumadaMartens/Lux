const namespace = "http://www.w3.org/2000/svg";
const segments = 24;

const variants = [
  "idle",
  "transform_opacity",
  "morph_property",
  "morph_script",
  "stroke_draw",
  "colour",
  "gradient_stop",
  "clip_script",
  "all",
];

function percentile(sorted, fraction) {
  if (sorted.length === 0) {
    return 0;
  }
  return sorted[Math.min(sorted.length - 1, Math.floor(sorted.length * fraction))];
}

function summarise(intervals, scriptTimes) {
  const sorted = [...intervals].sort((a, b) => a - b);
  const total = intervals.reduce((sum, value) => sum + value, 0);
  const median = percentile(sorted, 0.5);
  const scriptSorted = [...scriptTimes].sort((a, b) => a - b);
  const scriptTotal = scriptTimes.reduce((sum, value) => sum + value, 0);
  return {
    frames: intervals.length,
    mean_ms: total / Math.max(1, intervals.length),
    median_ms: median,
    p95_ms: percentile(sorted, 0.95),
    max_ms: sorted.at(-1) ?? 0,
    long_frames: intervals.filter((value) => value > median * 1.5).length,
    script_mean_ms: scriptTotal / Math.max(1, scriptTimes.length),
    script_p95_ms: percentile(scriptSorted, 0.95),
  };
}

function shape(radius, wobble, phase) {
  const points = [];
  for (let index = 0; index < segments; index += 1) {
    const angle = (index / segments) * Math.PI * 2;
    const distance = radius + wobble * Math.sin(angle * 4 + phase);
    points.push([12 + distance * Math.cos(angle), 12 + distance * Math.sin(angle)]);
  }
  const numbers = [points[0][0], points[0][1]];
  for (let index = 0; index < segments; index += 1) {
    const from = points[index];
    const to = points[(index + 1) % segments];
    numbers.push(
      from[0] + (to[0] - from[0]) / 3,
      from[1] + (to[1] - from[1]) / 3,
      from[0] + ((to[0] - from[0]) * 2) / 3,
      from[1] + ((to[1] - from[1]) * 2) / 3,
      to[0],
      to[1],
    );
  }
  return numbers;
}

function pathData(numbers) {
  let data = `M${numbers[0].toFixed(3)} ${numbers[1].toFixed(3)}`;
  for (let index = 2; index < numbers.length; index += 6) {
    data += `C${numbers[index].toFixed(3)} ${numbers[index + 1].toFixed(3)} ${numbers[index + 2].toFixed(3)} ${numbers[
      index + 3
    ].toFixed(3)} ${numbers[index + 4].toFixed(3)} ${numbers[index + 5].toFixed(3)}`;
  }
  return `${data}Z`;
}

const first = shape(9, 0, 0);
const second = shape(6, 3, 1);
const firstData = pathData(first);
const secondData = pathData(second);
const blend = new Array(first.length);

function blendData(amount) {
  for (let index = 0; index < first.length; index += 1) {
    blend[index] = first[index] + (second[index] - first[index]) * amount;
  }
  return pathData(blend);
}

function element(name, attributes) {
  const node = document.createElementNS(namespace, name);
  for (const [key, value] of Object.entries(attributes)) {
    node.setAttribute(key, value);
  }
  return node;
}

function buildIcon(index) {
  const svg = element("svg", { viewBox: "0 0 24 24" });
  const definitions = element("defs", {});
  const gradient = element("linearGradient", { id: `gradient${index}`, x1: "0", y1: "0", x2: "1", y2: "1" });
  const stopFirst = element("stop", { offset: "0", "stop-color": "#ffffff" });
  const stopSecond = element("stop", { offset: "1", "stop-color": "#0096ff" });
  gradient.append(stopFirst, stopSecond);
  const clip = element("clipPath", { id: `clip${index}` });
  const clipShape = element("path", { d: firstData });
  clip.append(clipShape);
  definitions.append(gradient, clip);
  const path = element("path", { d: firstData, fill: "currentColor" });
  svg.append(definitions, path);
  return { svg, path, stopFirst, clipShape, gradient: `url(#gradient${index})`, clip: `url(#clip${index})` };
}

const timing = { duration: 600, iterations: Infinity, direction: "alternate", easing: "ease-in-out" };

function sampled(node, keyframes, property, time = 500) {
  try {
    const animation = node.animate(keyframes, { duration: 1000, fill: "both", easing: "linear" });
    animation.currentTime = time;
    const value = getComputedStyle(node).getPropertyValue(property);
    animation.cancel();
    return value;
  } catch {
    return null;
  }
}

function probe() {
  const icon = buildIcon("probe");
  document.getElementById("stage").append(icon.svg);
  icon.path.setAttribute("stroke", "currentColor");
  icon.path.setAttribute("stroke-dasharray", "60");
  const result = {
    d_property: CSS.supports("d", 'path("M0 0L1 1")'),
    clip_path_function: CSS.supports("clip-path", 'path("M0 0L1 1Z")'),
    colour_mix_oklch: CSS.supports("color", "color-mix(in oklch, red, blue)"),
    linear_easing: false,
    animates_opacity: sampled(icon.svg, { opacity: [0, 0.5] }, "opacity") === "0.25",
    animates_transform: sampled(icon.svg, { transform: ["scale(1)", "scale(0.5)"] }, "transform") ===
      "matrix(0.75, 0, 0, 0.75, 0, 0)",
    animates_dash_offset: ["30px", "30"].includes(sampled(icon.path, { strokeDashoffset: [60, 0] }, "stroke-dashoffset")),
    animates_fill: sampled(icon.path, { fill: ["rgb(0 0 0)", "rgb(200 100 50)"] }, "fill") === "rgb(100, 50, 25)",
    animates_stop_colour:
      sampled(icon.stopFirst, { stopColor: ["rgb(0 0 0)", "rgb(200 100 50)"] }, "stop-color") === "rgb(100, 50, 25)",
    animates_d: false,
  };
  const pathFrames = { d: [`path("${firstData}")`, `path("${secondData}")`] };
  const firstPath = sampled(icon.path, pathFrames, "d", 0);
  const middlePath = sampled(icon.path, pathFrames, "d");
  const lastPath = sampled(icon.path, pathFrames, "d", 1000);
  result.animates_d = [firstPath, middlePath, lastPath].every((value) => value?.startsWith("path(")) &&
    firstPath !== lastPath && middlePath !== firstPath && middlePath !== lastPath;
  try {
    const animation = icon.svg.animate({ opacity: [0, 1] }, { duration: 1000, easing: "linear(0, 0.6 40%, 1)" });
    result.linear_easing = true;
    animation.cancel();
  } catch {
    result.linear_easing = false;
  }
  icon.svg.remove();
  return result;
}

async function probeFont(base64) {
  if (base64 === null) {
    return { tested: false };
  }
  const bytes = Uint8Array.from(atob(base64), (character) => character.charCodeAt(0));
  const sample = document.getElementById("sample");
  const before = sample.getBoundingClientRect().width;
  try {
    const face = new FontFace("LuxSpikeFace", bytes.buffer, { featureSettings: '"tnum"' });
    await face.load();
    document.fonts.add(face);
    sample.style.setProperty("font-family", "LuxSpikeFace");
    sample.style.setProperty("font-variant-numeric", "tabular-nums");
    await document.fonts.ready;
    const after = sample.getBoundingClientRect().width;
    return { tested: true, loaded: face.status === "loaded", width_before: before, width_after: after };
  } catch (error) {
    return { tested: true, loaded: false, error: String(error) };
  }
}

async function measure(variant, count, seconds) {
  const stage = document.getElementById("stage");
  stage.replaceChildren();
  const icons = [];
  for (let index = 0; index < count; index += 1) {
    const icon = buildIcon(index);
    stage.append(icon.svg);
    icons.push(icon);
  }
  const animations = [];
  let scripted = null;
  const use = (name) => variant === name || variant === "all";
  for (const icon of icons) {
    if (use("transform_opacity")) {
      animations.push(
        icon.svg.animate(
          { transform: ["scale(1) rotate(0deg)", "scale(0.6) rotate(180deg)"], opacity: [1, 0.4] },
          timing,
        ),
      );
    }
    if (variant === "morph_property") {
      animations.push(icon.path.animate({ d: [`path("${firstData}")`, `path("${secondData}")`] }, timing));
    }
    if (use("stroke_draw")) {
      icon.path.setAttribute("stroke", "currentColor");
      icon.path.setAttribute("stroke-width", "1.5");
      icon.path.setAttribute("stroke-dasharray", "60");
      if (variant === "stroke_draw") {
        icon.path.setAttribute("fill", "none");
      }
      animations.push(icon.path.animate({ strokeDashoffset: [60, 0] }, timing));
    }
    if (variant === "colour") {
      animations.push(icon.path.animate({ fill: ["rgb(255 255 255)", "rgb(0 150 255)"] }, timing));
    }
    if (use("gradient_stop")) {
      icon.path.setAttribute("fill", icon.gradient);
      animations.push(icon.stopFirst.animate({ stopColor: ["rgb(255 255 255)", "rgb(255 170 0)"] }, timing));
    }
    if (use("clip_script")) {
      icon.path.setAttribute("clip-path", icon.clip);
    }
  }
  if (use("morph_script") || use("clip_script")) {
    const start = performance.now();
    scripted = () => {
      const phase = ((performance.now() - start) % 1200) / 600;
      const data = blendData(phase > 1 ? 2 - phase : phase);
      for (const icon of icons) {
        if (use("morph_script")) {
          icon.path.setAttribute("d", data);
        }
        if (use("clip_script")) {
          icon.clipShape.setAttribute("d", data);
        }
      }
    };
  }
  const intervals = [];
  const scriptTimes = [];
  await new Promise((resolve) => {
    let previous = null;
    let begun = null;
    const tick = (now) => {
      if (scripted !== null) {
        const before = performance.now();
        scripted();
        scriptTimes.push(performance.now() - before);
      }
      if (previous !== null) {
        intervals.push(now - previous);
      } else {
        begun = now;
      }
      previous = now;
      if (now - begun >= seconds * 1000) {
        resolve();
        return;
      }
      requestAnimationFrame(tick);
    };
    requestAnimationFrame(tick);
  });
  for (const animation of animations) {
    animation.cancel();
  }
  return { variant, count, ...summarise(intervals.slice(5), scriptTimes.slice(5)) };
}

async function run(options) {
  const video = document.getElementById("video");
  let playing = false;
  if (options.media !== null) {
    video.src = options.media;
    try {
      await video.play();
      playing = true;
    } catch {
      playing = false;
    }
  }
  const support = probe();
  const font = await probeFont(options.font);
  const measurements = [];
  for (const variant of options.variants) {
    if (variant === "morph_property" && !support.animates_d) {
      measurements.push({ variant, skipped: "the d property does not animate in this engine" });
      continue;
    }
    for (const count of options.counts) {
      measurements.push(await measure(variant, count, options.seconds));
    }
  }
  return { playing, path_segments: segments, support, font, measurements };
}

globalThis.luxAnimationSpike = { run, variants };
