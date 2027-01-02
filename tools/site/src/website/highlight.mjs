const markup = /(<\/?[\w-]+|\/?>)|("[^"]*")|([\w-]+)(?==|[\s>])/g;
const code = /(\/\/.*)|("(?:[^"\\]|\\.)*")|\b(const|let|var|val|try|if|else|auto|return|await|new|this)\b|\b(\d+)\b|\b([A-Z]\w*)(?=[\s.(:,)&]|$)|\b([a-zA-Z_]\w*)(?=\()/g;
const shell = /^([\w-]+)|(\S+)/g;
const kinds = new Map([
  [markup, ["tag", "text", "name"]],
  [code, ["note", "text", "word", "number", "type", "call"]],
  [shell, ["call", "text"]],
]);

export function highlight(line, language) {
  const grammar = language === "CLI" ? shell : line.trimStart().startsWith("<") ? markup : code;
  const parts = [];
  let at = 0;
  for (const match of line.matchAll(grammar)) {
    const kind = kinds.get(grammar)[match.slice(1).findIndex((group) => group !== undefined)];
    if (match.index > at) parts.push({ text: line.slice(at, match.index) });
    parts.push({ text: match[0], kind });
    at = match.index + match[0].length;
  }
  if (at < line.length) parts.push({ text: line.slice(at) });
  return parts;
}
