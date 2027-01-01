import { drawThemes } from "./theme-drawings.mjs";

const hosts = document.querySelectorAll(".wall .preview");
const show = () => drawThemes(hosts, document.querySelector("input[name=moment]:checked").value).catch(() => {});

for (const input of document.querySelectorAll("input[name=moment]")) input.addEventListener("change", show);
window.addEventListener("luxlanguage", show);
show();
