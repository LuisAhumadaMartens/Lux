export const descriptionLimit = 160;

export function summarise(text) {
  const plain = text.replace(/\s+/g, " ").trim();
  if (plain.length <= descriptionLimit) return plain;
  const head = plain.slice(0, descriptionLimit);
  const sentence = head.lastIndexOf(". ");
  if (sentence >= descriptionLimit / 2) return head.slice(0, sentence + 1);
  return head.slice(0, head.lastIndexOf(" ")).replace(/[.,;:]$/, "") + "…";
}
