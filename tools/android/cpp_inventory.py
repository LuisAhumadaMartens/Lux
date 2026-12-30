import collections
import re


HEADER_INSTALL = re.compile(
    r'\binstall\s*\(\s*DIRECTORY\s+"?include/?"?\s+DESTINATION\s+"?\$\{CMAKE_INSTALL_INCLUDEDIR\}"?(?=\s|\))',
    re.I,
)
COMMENTS_AND_LITERALS = re.compile(
    r'//[^\n]*|/\*[\s\S]*?\*/|"(?:\\.|[^"\\])*"|(?<!\w)\'(?:\\.|[^\'\\])*\''
)
DIRECTIVE = re.compile(r'^\s*#([^\n\\]*(?:\\\n[^\n\\]*)*)', re.M)
TOKEN = re.compile(
    r'"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'|\d[\w\'.]*|[A-Za-z_]\w*|::|<=>|\[\[|\]\]|->|[^\s]'
)
IDENTIFIER = re.compile(r'[A-Za-z_]\w*')
GROUPS = {"(": ")", "[": "]", "[[": "]]", "{": "}"}
INTERNAL = {"internal", "detail"}


def installed_headers(root):
    for layer in ("antumbra", "penumbra", "umbra"):
        for cmake in sorted((root / layer).rglob("CMakeLists.txt")):
            if HEADER_INSTALL.search(cmake.read_text(encoding="utf-8")):
                include = cmake.parent / "include"
                for header in sorted(include.rglob("*")):
                    if header.suffix in {".h", ".hh", ".hpp", ".hxx"}:
                        yield header.relative_to(include).as_posix(), header


def matching_groups(tokens):
    closes = {}
    stack = []
    for index, token in enumerate(tokens):
        if token in GROUPS:
            stack.append((index, GROUPS[token]))
        elif token in GROUPS.values():
            if not stack or stack[-1][1] != token:
                raise ValueError(f"Unmatched C++ token {token}")
            start, _ = stack.pop()
            closes[start] = index
    if stack:
        raise ValueError("Unclosed C++ declaration group")
    return closes


def declaration_name(prefix):
    if not prefix:
        return None
    if prefix[0] == "using":
        return prefix[1] if prefix[1] != "namespace" else None
    if "operator" in prefix:
        operator = prefix.index("operator")
        tail = prefix[operator + 1:]
        if tail[:2] in (["(", ")"], ["[", "]"]):
            return "operator" + "".join(tail[:2])
        return "operator" + "".join(tail[:tail.index("(")])
    if prefix[0] == "friend" and prefix[1] in {"class", "struct"}:
        return None
    before_initializer = prefix[:prefix.index("=")] if "=" in prefix else prefix
    if "(" in before_initializer:
        depth = 0
        for index, token in enumerate(before_initializer):
            if token == "<":
                depth += 1
            elif token == ">":
                depth -= 1
            elif token == "(" and depth == 0:
                if prefix[index + 1:index + 2] == ["*"]:
                    return prefix[index + 2]
                name = prefix[index - 1]
                return "~" + name if prefix[index - 2:index - 1] == ["~"] else name
    if "[" in before_initializer:
        before_initializer = before_initializer[:before_initializer.index("[")]
    names = [token for token in before_initializer if IDENTIFIER.fullmatch(token)]
    return names[-1] if names else None


def declarators(tokens, closes, start, end):
    if tokens[start:start + 1] == ["using"]:
        yield tokens[start:end]
        return
    index = start
    angles = 0
    initialized = False
    while index < end:
        token = tokens[index]
        if token in GROUPS:
            index = closes[index] + 1
            continue
        if token == ":" and not angles and not initialized:
            end = index
            break
        if token == "=" and not angles:
            initialized = True
        elif not initialized:
            angles += (token == "<") - (token == ">" and angles > 0)
        if token == "," and not angles and tokens[index - 1] != "operator":
            yield tokens[start:index]
            start = index + 1
            initialized = False
        index += 1
    yield tokens[start:end]


def without_specifiers(prefix):
    result = []
    index = 0
    if prefix[:2] == ["template", "<"]:
        depth = 1
        index = 2
        while depth:
            depth += (prefix[index] == "<") - (prefix[index] == ">")
            index += 1
    while index < len(prefix):
        if prefix[index] == "[[":
            index = prefix.index("]]", index) + 1
        else:
            result.append(prefix[index])
            index += 1
    return result


def declarations(tokens, closes, start, end, owner=(), kind="namespace"):
    names = collections.Counter()
    public = kind != "class"
    prefix_start = index = start
    while index < end:
        token = tokens[index]
        if token in {"public", "protected", "private"} and tokens[index + 1] == ":":
            public = token == "public"
            index += 2
            prefix_start = index
            continue
        if token in {"(", "[", "[["}:
            index = closes[index] + 1
            continue
        if token not in {"{", ";"} and not (kind == "enum" and token == ","):
            index += 1
            continue
        prefix_end = index
        declaration_start = prefix_start
        prefix = without_specifiers(tokens[declaration_start:prefix_end])
        body_start = index + 1
        body_end = closes[index] if token == "{" else body_start
        index = body_end + (token == "{")
        if token == "{" and index < end and tokens[index] in {",", "{"} and "(" in prefix and ":" in prefix:
            continue
        prefix_start = index
        if not prefix or not public:
            continue
        if prefix[0] == "namespace":
            if "=" in prefix:
                names["::".join((*owner, prefix[1]))] += 1
                continue
            scope = tuple(item for item in prefix[1:] if item != "::")
            if token == "{" and scope and INTERNAL.isdisjoint(scope):
                names.update(declarations(tokens, closes, body_start, body_end, owner + scope))
            continue
        if prefix == ["extern", '"C"']:
            names.update(declarations(tokens, closes, body_start, body_end, owner))
            continue
        compound = prefix[1:] if prefix[0] == "typedef" else prefix
        if compound[0] in {"class", "struct", "union", "enum"}:
            offset = 2 if compound[0] == "enum" and compound[1] in {"class", "struct"} else 1
            name = compound[offset]
            if token == "{":
                names["::".join((*owner, name))] += 1
                names.update(declarations(tokens, closes, body_start, body_end, (*owner, name), compound[0]))
                if prefix[0] == "typedef":
                    alias_end = tokens.index(";", index, end)
                    for alias in declarators(tokens, closes, index, alias_end):
                        alias_name = declaration_name(alias)
                        if alias_name and alias_name != name:
                            names["::".join((*owner, alias_name))] += 1
                    index = alias_end + 1
                    prefix_start = index
            elif prefix[0] == "typedef":
                names["::".join((*owner, compound[-1]))] += 1
            continue
        pieces = declarators(tokens, closes, declaration_start, prefix_end) if kind != "enum" else [prefix]
        for piece in pieces:
            name = declaration_name(without_specifiers(piece))
            if name is not None:
                names["::".join((*owner, name))] += 1
    if kind == "enum" and prefix_start < end:
        name = declaration_name(tokens[prefix_start:end])
        names["::".join((*owner, name))] += 1
    return names


def public_declarations(header):
    content = COMMENTS_AND_LITERALS.sub(
        lambda match: " " if match[0].startswith(("//", "/*")) else match[0],
        header.read_text(encoding="utf-8"),
    )
    macros = collections.Counter(
        name for name in re.findall(r"^#define\s+(\w+)", content, re.M)
        if not name.endswith("_H_")
    )
    tokens = TOKEN.findall(DIRECTIVE.sub("", content))
    return declarations(tokens, matching_groups(tokens), 0, len(tokens)) + macros
