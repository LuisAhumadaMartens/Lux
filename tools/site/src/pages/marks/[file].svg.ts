import { markSvg } from "../../website/marks.mjs";

export function getStaticPaths() {
  return ["white", "ink"].map(file => ({ params: { file } }));
}

export function GET({ params }) {
  return new Response(markSvg(params.file), { headers: { "Content-Type": "image/svg+xml" } });
}
