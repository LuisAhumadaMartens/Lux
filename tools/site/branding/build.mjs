import { mkdirSync, readFileSync, writeFileSync, copyFileSync } from "node:fs";
import { fileURLToPath } from "node:url";
import { signature } from "./signature.mjs";
import { markSvg } from "../src/website/marks.mjs";

const target = fileURLToPath(new URL("../public/brand/",import.meta.url));
mkdirSync(target,{recursive:true});
const glyphs = JSON.parse(readFileSync(new URL("wordmark.json",import.meta.url),"utf8"));
const read = name => readFileSync("public/"+name+".svg","utf8");
const poses = ["perch","walk","sphinx"];
const ink = "#091935";
const white = "#FFFFFF";
const inner = svg => svg.slice(svg.indexOf("</metadata>")+11,svg.lastIndexOf("</svg>")).trim();
const asset = (name,w,h,title,content) => {
  const svg = '<svg xmlns="http://www.w3.org/2000/svg" width="'+w+'" height="'+h+'" viewBox="0 0 '+w+' '+h+'" role="img" aria-label="'+title+'">'+signature+'\n'+content+'\n</svg>\n';
  writeFileSync(target+name+".svg",svg);
};
const translate = (x,y,scale,content) => '<g transform="translate('+x+' '+y+') scale('+scale+')">'+content+'</g>';
function place(source,x,y,height) {
  const [left,top,,h] = source.match(/viewBox="([^"]+)"/)[1].split(" ").map(Number);
  return translate(x,y,height/h,'<g transform="translate('+(-left)+' '+(-top)+')">'+inner(source)+'</g>');
}
const word = (colour,x,y,size) => translate(x,y,size/1000,'<path class="word" fill="'+colour+'" d="'+glyphs.path+'"/>');
const scene = (dark,lockup) => {
  const step = 19;
  const centre = 640;
  const baseline = 252;
  const start = centre - 7 * step;
  const end = centre + 32 * step;
  const halfStep = step / 2;
  const lineCells = `M${start - halfStep} ${baseline - halfStep}H${end + halfStep}v${step}H${start - halfStep}Z`;
  const bg = dark ? "#090D15" : "#F7F9FD";
  const dots = dark ? "#69BBFF" : "#1057DB";
  const glow = dark ? "#006EFF" : "#4CA1FF";
  return '<defs><radialGradient id="glow"><stop stop-color="'+glow+'" stop-opacity=".18"/><stop offset="1" stop-color="'+glow+'" stop-opacity="0"/></radialGradient>'+
    `<pattern id="dots" width="${step}" height="${step}" patternUnits="userSpaceOnUse"><circle cx="${centre % step}" cy="${baseline % step}" r="1.15" fill="${dots}"/></pattern>`+
    '<linearGradient id="fade"><stop stop-color="white" stop-opacity=".24"/><stop offset=".21" stop-color="white" stop-opacity=".075"/><stop offset=".48" stop-color="white" stop-opacity=".24"/><stop offset=".86" stop-color="white" stop-opacity=".3"/><stop offset="1" stop-color="white" stop-opacity=".18"/></linearGradient>'+
    `<mask id="veil"><path d="M0 0H1280V320H0Z ${lineCells}" fill-rule="evenodd" fill="url(#fade)"/></mask></defs>`+
    '<rect width="1280" height="320" fill="'+bg+'"/><ellipse cx="944" cy="245" rx="563" ry="304" fill="url(#glow)"/>'+
    '<rect width="1280" height="320" fill="url(#dots)" mask="url(#veil)"/>'+
    `<path d="M${start} ${baseline}H${end}" stroke="${dots}" opacity=".22"/>`+
    translate(88,65,.95,lockup)+place(read("perch"),589,79,175)+place(read("walk"),762,57,197)+place(read("sphinx"),1006,128,126);
};
for (const mode of ["on-light","on-dark","adaptive"]) {
  const dark = mode==="on-dark";
  const adaptive = mode==="adaptive";
  const colour = dark ? white : ink;
  const style = adaptive ? '<style>@media (prefers-color-scheme: dark){.word,.play{fill:#FFFFFF}}</style>' : "";
  const icon = adaptive ? read("logo").replace(/  <style>.*?<\/style>\n/,"") : markSvg(dark ? "white" : "ink");
  const lockup = place(icon,0,0,200)+word(colour,231,45,150);
  asset("lux-"+mode,427,200,"Lux",style+lockup);
  asset("wordmark-"+mode,1250,740,"Lux",style+word(colour,8,8,1000));
  if (!adaptive) {
    asset("symbol-"+mode,546,546,"Lux",place(icon,0,0,546));
    asset("banner-"+(dark?"dark":"light"),1280,320,"Lux with three blue cats",scene(dark,lockup));
  }
}
for (const name of poses) {
  const source = read(name);
  const [,,width,height] = source.match(/viewBox="([^"]+)"/)[1].split(" ").map(Number);
  asset("cat-"+name,width,height,"Lux · "+name,place(source,0,0,height));
}
copyFileSync("public/favicon.svg",target+"favicon.svg");
copyFileSync("public/logo.svg",target+"symbol-adaptive.svg");
copyFileSync("public/fonts/open-sans/OFL.txt",target+"OFL.txt");
