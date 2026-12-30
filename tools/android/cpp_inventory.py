import collections
import os
import pathlib
import re


HEADER_SUFFIXES = {".h", ".hh", ".hpp", ".hxx"}
HEADER_DIRECTORY_RULE = ["DIRECTORY", "include/", "DESTINATION", "${CMAKE_INSTALL_INCLUDEDIR}"]
CMAKE_SKIPPED = {"node_modules", "vcpkg_installed"}
CMAKE_COMMENTS_AND_STRINGS = re.compile(r'"(?:\\.|[^"\\])*"|#\[(=*)\[[\s\S]*?\]\1\]|#[^\n]*')
CMAKE_COMMAND = re.compile(r'"(?:\\.|[^"\\])*"|\b(install|file|cmake_language)\s*\(', re.I)
CMAKE_COMMAND_NAME = re.compile(r"[A-Za-z_]\w*")
CMAKE_UNFOLLOWED_TARGETS = {"cmake_language", "install"}
CMAKE_ARGUMENT = re.compile(r'"((?:\\.|[^"\\])*)"|([()])|((?:\\.|[^\s"()\\])+)')
CMAKE_HEADER_PROPERTIES = re.compile(r"\b(?:PUBLIC_HEADER|PRIVATE_HEADER)\b")
PACKAGE_CONFIG_SOURCE = re.compile(r"(?:\$\{CMAKE_CURRENT_(?:BINARY|SOURCE)_DIR\}/)?[\w+./-]+\.cmake")
COMMENTS_AND_LITERALS = re.compile(
    r'//[^\n]*|/\*[\s\S]*?\*/|"(?:\\.|[^"\\])*"|(?<!\w)(?:u8|[uUL])?\'(?:\\.|[^\'\\])*\''
)
DIRECTIVE = re.compile(r'^[ \t]*#(?:\\[\s\S]|[^\\\n])*', re.M)
DEFINE = re.compile(r"^[ \t]*#[ \t]*define[ \t]+(\w+)(.*)", re.M)
MACRO_VALUE = re.compile(r'(?:\d\w*|\(\(\w+\)\d\w*\)|"[^"\\]*")?')
CONDITIONAL = re.compile(r"[ \t]*#[ \t]*(ifn?def|if|elif(?:n?def)?|else|endif)\b(.*)")
TOKEN = re.compile(
    r'"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'|\d[\w\'.]*|[A-Za-z_]\w*|::|<=>|<<|<=|\[\[|\]\]|->|[^\s]'
)
IDENTIFIER = re.compile(r'[A-Za-z_]\w*')
GROUPS = {"(": ")", "[": "]", "[[": "]]", "{": "}"}
ACCESS = {"public", "protected", "private"}
BOUNDARIES = {";", "{", "}", ":", ","}
C_LINKAGE_GUARD = (["extern", '"C"', "{"], ["}"])
INTERNAL = {"internal", "detail"}
CLASS_KEYS = {"class", "struct", "union", "enum"}
SPECIFIERS = {"consteval", "constexpr", "explicit", "extern", "friend", "inline", "static", "virtual", '"C"'}
TYPE_PREFIXES = SPECIFIERS | {"const", "volatile"}
CALLED_SPECIFIERS = {"decltype", "explicit", "noexcept"}
KEYWORDS = frozenset("""
    alignas alignof asm auto bool break case catch char char8_t char16_t char32_t class concept const consteval
    constexpr constinit const_cast continue co_await co_return co_yield decltype default delete do double
    dynamic_cast else enum explicit export extern false float for friend goto if inline int long mutable
    namespace new noexcept nullptr operator private protected public register reinterpret_cast requires return
    short signed sizeof static static_assert static_cast struct switch template this thread_local throw true try
    typedef typeid typename union unsigned using virtual void volatile wchar_t while
""".split())


def is_outside_project(root, directory):
    if any((directory / marker).exists() for marker in (".git", ".vcpkg-root", "CMakeCache.txt")):
        return True
    return directory.name == "build" and (
        directory.parent == root or any(directory.parent.glob("build.gradle*")))


def cmake_files(root):
    for directory, subdirectories, names in os.walk(root):
        directory = pathlib.Path(directory)
        subdirectories[:] = sorted(
            name for name in subdirectories
            if not name.startswith(".") and name not in CMAKE_SKIPPED
            and (directory / name).relative_to(root).as_posix() != "cmake/ports"
            and not is_outside_project(root, directory / name)
        )
        for name in sorted(names):
            if name == "CMakeLists.txt" or name.endswith((".cmake", ".cmake.in")):
                yield directory / name


def cmake_commands(content):
    content = CMAKE_COMMENTS_AND_STRINGS.sub(lambda match: match[0] if match[0].startswith('"') else " ", content)
    for command in CMAKE_COMMAND.finditer(content):
        if not command[1]:
            continue
        arguments = []
        depth = 1
        for argument in CMAKE_ARGUMENT.finditer(content, command.end()):
            depth += (argument[2] == "(") - (argument[2] == ")")
            if not depth:
                break
            arguments.append(next(group for group in argument.groups() if group is not None))
        else:
            raise ValueError(f"Unclosed CMake {command[1]} command")
        yield command[1].lower(), arguments


def calls_a_followed_command(arguments):
    if arguments[:1] not in (["CALL"], ["DEFER"]) or "CALL" not in arguments[:-1]:
        return False
    target = arguments[arguments.index("CALL") + 1]
    return bool(CMAKE_COMMAND_NAME.fullmatch(target)) and target.lower() not in CMAKE_UNFOLLOWED_TARGETS


def installs_headers(path):
    content = path.read_text(encoding="utf-8")
    if CMAKE_HEADER_PROPERTIES.search(content):
        raise ValueError(f"{path}: unsupported public header property")
    found = False
    for command, arguments in cmake_commands(content):
        keyword = arguments[0] if arguments else ""
        if command == "file":
            supported = keyword.upper() != "INSTALL"
        elif command == "cmake_language":
            supported = calls_a_followed_command(arguments)
        elif keyword == "DIRECTORY":
            supported = arguments == HEADER_DIRECTORY_RULE and path.name == "CMakeLists.txt"
            found = found or supported
        elif keyword == "FILES":
            supported = len(arguments) > 3 and arguments[-2] == "DESTINATION" and all(
                PACKAGE_CONFIG_SOURCE.fullmatch(source) for source in arguments[1:-2])
        elif keyword == "TARGETS":
            supported = "FILE_SET" not in arguments
        else:
            supported = keyword == "EXPORT"
        if not supported:
            raise ValueError(f"{path}: unsupported install rule: {command}({' '.join(arguments)})")
    return found


def installed_headers(root):
    for cmake in cmake_files(root):
        if not installs_headers(cmake):
            continue
        include = cmake.parent / "include"
        for header in sorted(include.rglob("*")):
            if header.is_dir():
                continue
            if header.suffix not in HEADER_SUFFIXES:
                raise ValueError(f"{header}: installed file is not a recognised header")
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


def unsupported(tokens):
    return ValueError("Cannot inventory C++ declaration: " + " ".join(tokens))


def reject_class_keys(tokens):
    if not CLASS_KEYS.isdisjoint(tokens):
        raise unsupported(tokens)


def is_name(token):
    return bool(IDENTIFIER.fullmatch(token)) and token not in KEYWORDS


def closing_angle(tokens, start):
    depth = 0
    index = start
    while index < len(tokens):
        token = tokens[index]
        if token in {"(", "[", "[[", "{"}:
            index = matching_groups(tokens[index:])[0] + index
        depth += (token == "<") - (token == ">")
        if not depth:
            return index
        index += 1
    return None


def operator_end(tokens, index):
    index += 1
    if tokens[index:index + 2] in (["(", ")"], ["[", "]"]):
        return index + 2
    while index < len(tokens) and not (
            tokens[index] in GROUPS or tokens[index] == "::" or IDENTIFIER.fullmatch(tokens[index])):
        index += 1
    return index


def declarator_position(tokens, wanted):
    closes = matching_groups(tokens)
    angles = index = 0
    while index < len(tokens):
        token = tokens[index]
        if not angles and token in wanted:
            return index
        if token == "operator":
            index = operator_end(tokens, index)
            continue
        if token in GROUPS:
            index = closes[index] + 1
            continue
        angles += (token == "<") - (token == ">" and angles > 0)
        index += 1
    return None


def before_initializer(tokens):
    return tokens[:declarator_position(tokens, {"="})]


def operator_position(tokens):
    closes = matching_groups(tokens)
    angles = index = 0
    while index < len(tokens):
        token = tokens[index]
        if token == "operator":
            if angles:
                raise unsupported(tokens)
            return index
        if not angles and (token == "=" or (token == "(" and tokens[index - 1] not in CALLED_SPECIFIERS)):
            return None
        if token in GROUPS:
            index = closes[index] + 1
            continue
        angles += (token == "<") - (token == ">" and angles > 0)
        index += 1
    return None


def parameter_list(tokens):
    closes = matching_groups(tokens)
    depth = 0
    index = 0
    while index < len(tokens):
        token = tokens[index]
        if token == "(" and not depth and tokens[index - 1] not in CALLED_SPECIFIERS:
            return index
        if token in GROUPS:
            index = closes[index]
        depth += (token == "<") - (token == ">" and depth > 0)
        index += 1
    return None


def declaration_name(tokens, owner=None, continued=False):
    if not tokens:
        raise unsupported(tokens)
    position = operator_position(tokens)
    if position is not None:
        tail = tokens[position + 1:]
        if tail[:2] in (["(", ")"], ["[", "]"]):
            return "operator" + "".join(tail[:2])
        if "(" not in tail:
            raise unsupported(tokens)
        return "operator" + "".join(tail[:tail.index("(")])
    head = before_initializer(tokens)
    paren = parameter_list(head)
    if paren is not None:
        after = matching_groups(head)[paren] + 1
        pointer = head[paren + 1:paren + 2] == ["*"]
        if not pointer and (head[paren + 1:paren + 2] == ["&"] or head[after:after + 1] in (["("], ["["])):
            raise unsupported(tokens)
        if pointer:
            name, start = head[paren + 2], paren
        else:
            name, start = head[paren - 1], paren - 1
            if head[start - 1:start] == ["~"]:
                name, start = "~" + name, start - 1
        typed = any(token not in SPECIFIERS for token in head[:start])
        if not is_name(name.removeprefix("~")) or not (typed or name.removeprefix("~") == owner):
            raise unsupported(tokens)
        return name
    if "[" in head:
        head = head[:head.index("[")]
    if not head or not is_name(head[-1]):
        raise unsupported(tokens)
    if continued:
        if any(token not in {"*", "&", "const"} for token in head[:-1]):
            raise unsupported(tokens)
    elif not any(token not in SPECIFIERS for token in head[:-1]):
        raise unsupported(tokens)
    return head[-1]


def declarators(tokens):
    closes = matching_groups(tokens)
    start = index = angles = 0
    initialized = False
    width = None
    while index < len(tokens):
        token = tokens[index]
        if token == "operator":
            index = operator_end(tokens, index)
            continue
        if token in GROUPS:
            index = closes[index] + 1
            continue
        if token == ":" and not angles and not initialized and width is None:
            width = index
            if parameter_list(tokens[start:index]) is not None:
                break
        if token == "=" and not angles:
            initialized = True
        elif not initialized:
            angles += (token == "<") - (token == ">" and angles > 0)
        elif token == "<" and IDENTIFIER.fullmatch(tokens[index - 1]):
            closing = closing_angle(tokens, index)
            if closing is not None and "=" not in tokens[index:closing]:
                index = closing
        if token == "," and not angles:
            yield tokens[start:index if width is None else width]
            start = index + 1
            initialized = False
            width = None
        index += 1
    yield tokens[start:len(tokens) if width is None else width]


def check_template_parameters(tokens):
    closes = matching_groups(tokens)
    index = depth = start = 0
    while index < len(tokens):
        token = tokens[index]
        if token in GROUPS:
            reject_class_keys(tokens[index:closes[index] + 1])
            index = closes[index] + 1
            continue
        if token in CLASS_KEYS:
            if token != "class" or index != start:
                raise unsupported(tokens)
            end = index + 1
            if tokens[end:end + 3] == [".", ".", "."]:
                end += 3
            if end < len(tokens) and is_name(tokens[end]):
                end += 1
            if end < len(tokens) and tokens[end] not in {"=", ","}:
                raise unsupported(tokens)
        depth += (token == "<") - (token == ">" and depth > 0)
        if token == "," and not depth:
            start = index + 1
        index += 1


def without_specifiers(prefix):
    closes = matching_groups(prefix)
    result = []
    index = 0
    while index < len(prefix):
        if prefix[index:index + 2] == ["template", "<"]:
            closing = closing_angle(prefix, index + 1)
            if closing is None:
                raise unsupported(prefix)
            check_template_parameters(prefix[index + 2:closing])
            index = closing + 1
        elif prefix[index] == "[[":
            reject_class_keys(prefix[index:closes[index] + 1])
            index = closes[index] + 1
        elif prefix[index:index + 2] == ["alignas", "("]:
            reject_class_keys(prefix[index:closes[index + 1] + 1])
            index = closes[index + 1] + 1
        else:
            result.append(prefix[index])
            index += 1
    return result


def is_class_head(compound, closing_token):
    offset = 2 if compound[0] == "enum" and compound[1:2] in (["class"], ["struct"]) else 1
    if len(compound) <= offset or not is_name(compound[offset]):
        return None
    rest = compound[offset + 1:]
    if rest[:1] == ["<"]:
        closing = closing_angle(rest, 0)
        rest = rest[closing + 1:] if closing is not None else rest
    bases = rest[:1] in (["final"], [":"])
    if closing_token == "{":
        return compound[offset] if not rest or bases else None
    return compound[offset] if not rest or (compound[0] == "enum" and rest[0] == ":") else None


def elaborated_types(piece):
    positions = {i for i, item in enumerate(piece) if item in CLASS_KEYS}
    if not positions:
        return []
    if operator_position(piece) is not None:
        raise unsupported(piece)
    starts = [0]
    paren = parameter_list(before_initializer(piece))
    if paren is not None:
        end = matching_groups(piece)[paren]
        parameters = piece[paren + 1:end]
        start = paren + 1
        for parameter in declarators(parameters):
            starts.append(start)
            start += len(parameter) + 1
        trailing = piece[end + 1:]
        arrow = declarator_position(trailing, {"->", "="})
        if arrow is not None and trailing[arrow] == "->":
            starts.append(end + arrow + 2)
    names = []
    for start in starts:
        while start < len(piece) and piece[start] in TYPE_PREFIXES:
            start += 1
        if start not in positions:
            continue
        if (start + 1 >= len(piece) or not is_name(piece[start + 1])
                or piece[start + 2:start + 3] in (["::"], ["<"])):
            raise unsupported(piece)
        if piece[start] != "enum":
            names.append(piece[start + 1])
        positions.remove(start)
    if positions:
        raise unsupported(piece)
    return names


def using_names(prefix):
    if prefix[1] in {"namespace", "enum"}:
        raise unsupported(prefix)
    if "=" in prefix:
        if prefix[2] != "=":
            raise unsupported(prefix)
        return [prefix[1]]
    return [piece[-1] for piece in declarators(prefix[1:])]


def declarations(tokens, closes, start, end, type_definitions, owner=(), kind="namespace", visible=True):
    names = collections.Counter()
    public = visible and kind != "class"
    prefix_start = index = start

    def record(name):
        names["::".join((*owner, name))] += 1

    while index < end:
        token = tokens[index]
        if token in ACCESS and tokens[index + 1] == ":":
            public = visible and token == "public"
            index += 2
            prefix_start = index
            continue
        if token in {"(", "[", "[["}:
            index = closes[index] + 1
            continue
        if token not in {"{", ";"} and not (kind == "enum" and token == ","):
            index += 1
            continue
        declaration_start = prefix_start
        prefix = without_specifiers(tokens[declaration_start:index])
        if token == "{" and declarator_position(prefix, {"="}) is not None:
            if "friend" in tokens[index:closes[index]]:
                raise unsupported(prefix)
            index = closes[index] + 1
            continue
        body_start = index + 1
        body_end = closes[index] if token == "{" else body_start
        index = body_end + (token == "{")
        constructor = "(" in prefix and ":" in prefix
        if token == "{" and constructor and index < end and tokens[index] in {",", "{"}:
            continue
        prefix_start = index
        if not prefix:
            continue
        alias = prefix[0] == "typedef"
        compound = prefix[1:] if alias else prefix
        if not public and not ("friend" in prefix and "(" in prefix):
            if prefix[:2] in (["friend", "class"], ["friend", "struct"], ["friend", "union"]) and token == ";":
                reject_class_keys(prefix[2:])
                continue
            name = is_class_head(compound, token) if compound and compound[0] in CLASS_KEYS else None
            if name is not None:
                reject_class_keys(compound[2:])
                if token == "{":
                    names.update(declarations(tokens, closes, body_start, body_end, type_definitions,
                                              (*owner, name), compound[0], False))
            else:
                reject_class_keys(prefix)
                if "friend" in tokens[body_start:body_end]:
                    raise unsupported(prefix)
            continue
        if kind == "enum":
            reject_class_keys(prefix)
            if token == "{" or not is_name(prefix[0]) or prefix[1:2] not in ([], ["="]):
                raise unsupported(prefix)
            record(prefix[0])
            continue
        namespace = prefix[1:] if prefix[0] == "inline" else prefix
        if namespace[:1] == ["namespace"]:
            if "=" in namespace and token == ";":
                record(namespace[1])
                continue
            scope = tuple(item for item in namespace[1:] if item not in {"::", "inline"})
            inlined = scope if prefix[0] == "inline" else [
                name for keyword, name in zip(namespace, namespace[1:]) if keyword == "inline"]
            if token != "{" or not scope or not all(map(is_name, scope)) or not INTERNAL.isdisjoint(inlined):
                raise unsupported(prefix)
            if INTERNAL.isdisjoint(scope):
                names.update(declarations(tokens, closes, body_start, body_end, type_definitions, owner + scope))
            continue
        if prefix == ["extern", '"C"'] and token == "{":
            names.update(declarations(tokens, closes, body_start, body_end, type_definitions, owner))
            continue
        if prefix[0] == "static_assert" and token == ";":
            reject_class_keys(prefix)
            continue
        if prefix[0] == "using":
            if token != ";":
                raise unsupported(prefix)
            reject_class_keys(prefix)
            for name in using_names(prefix):
                record(name)
            continue
        if prefix[0] == "friend" and "(" not in prefix and token == ";":
            reject_class_keys(prefix[2:])
            continue
        if compound[0] == "requires" and not CLASS_KEYS.isdisjoint(compound):
            raise unsupported(prefix)
        if compound[0] in CLASS_KEYS:
            name = is_class_head(compound, token)
            specialisation = compound[2:3] == ["<"]
            if name is not None:
                reject_class_keys(compound[2:])
            if name is not None and token == "{":
                record(name)
                if not specialisation:
                    type_definitions["::".join((*owner, name))] = True
                names.update(declarations(tokens, closes, body_start, body_end, type_definitions,
                                          (*owner, name), compound[0]))
                if alias:
                    alias_end = tokens.index(";", index, end)
                    for position, piece in enumerate(declarators(tokens[index:alias_end])):
                        alias_name = declaration_name([compound[0], *piece] if not position else piece,
                                                      continued=bool(position))
                        if alias_name != name:
                            record(alias_name)
                    index = prefix_start = alias_end + 1
                continue
            if name is not None and not alias:
                if specialisation:
                    raise unsupported(compound)
                type_definitions.setdefault("::".join((*owner, name)), False)
                continue
        if token == "{" and "operator" not in prefix and not CLASS_KEYS.isdisjoint(prefix) and parameter_list(
                prefix) is None:
            raise unsupported(prefix)
        if token == "{" and "friend" in tokens[body_start:body_end]:
            raise unsupported(prefix)
        if kind != "namespace":
            reject_class_keys(compound)
        for position, piece in enumerate(declarators(compound)):
            if not piece:
                raise unsupported(compound)
            name = declaration_name(piece, owner[-1] if owner else None, continued=bool(position))
            if kind == "namespace":
                for type_name in elaborated_types(piece):
                    if alias and name == type_name:
                        raise unsupported(piece)
                    type_definitions.setdefault("::".join((*owner, type_name)), False)
            record(name)
    remainder = without_specifiers(tokens[prefix_start:end])
    if remainder and public:
        reject_class_keys(remainder)
        if kind != "enum" or not is_name(remainder[0]) or remainder[1:2] not in ([], ["="]):
            raise unsupported(remainder)
        record(remainder[0])
    return names


def conditional_error(tokens):
    return ValueError("Cannot inventory conditional C++ declaration: " + " ".join(tokens))


def check_branch(condition, before, branch):
    if not branch or (condition == "ifdef __cplusplus" and branch in C_LINKAGE_GUARD):
        return
    try:
        closes = matching_groups(branch)
    except ValueError as error:
        raise conditional_error(branch) from error
    index = 0
    while index < len(branch):
        if branch[index] in ACCESS and branch[index + 1:index + 2] == [":"]:
            raise conditional_error(branch)
        index = closes.get(index, index) + 1
    if (before and before not in BOUNDARIES) or branch[-1] not in BOUNDARIES:
        raise conditional_error(branch)


def declaration_tokens(content):
    tokens = []
    branches = []
    position = 0
    for directive in DIRECTIVE.finditer(content):
        tokens += TOKEN.findall(content[position:directive.start()])
        position = directive.end()
        conditional = CONDITIONAL.match(directive[0])
        if not conditional:
            continue
        keyword = conditional[1]
        if not keyword.startswith("if"):
            if not branches:
                raise conditional_error(["#" + keyword])
            condition, start = branches.pop()
            check_branch(condition, tokens[start - 1] if start else None, tokens[start:])
        if keyword != "endif":
            branches.append((f"{keyword} {conditional[2].strip()}", len(tokens)))
    if branches:
        raise conditional_error(["#" + branches[-1][0]])
    return tokens + TOKEN.findall(content[position:])


def macro_names(content):
    names = collections.Counter()
    for name, replacement in DEFINE.findall(content):
        guard = name.endswith("_H_")
        value = replacement.strip()
        if not MACRO_VALUE.fullmatch(value) or (guard and value):
            raise ValueError(f"Cannot inventory C++ macro: {name} {value}")
        if not guard:
            names[name] += 1
    return names


def public_declarations(header):
    source = header.read_text(encoding="utf-8")
    source = re.sub(r"\\[ \t]*\n", "", source)
    content = COMMENTS_AND_LITERALS.sub(
        lambda match: " " if match[0].startswith(("//", "/*")) else match[0], source)
    if re.search(r'\b(?:u8|[uUL])?R"', content):
        raise ValueError(f"{header}: cannot inventory raw string literals")
    try:
        macros = macro_names(content)
        tokens = declaration_tokens(content)
        type_definitions = {}
        names = declarations(tokens, matching_groups(tokens), 0, len(tokens), type_definitions)
        names.update(name for name, defined in type_definitions.items() if not defined)
        return names + macros
    except ValueError as error:
        raise ValueError(f"{header}: {error}") from error
