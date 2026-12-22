import json
import re

IGNORED = frozenset({
    "$schema", "$id", "$defs", "title", "description", "default", "examples",
})
UNEVALUATED = "unevaluatedProperties"
SCHEMA_MAPS = frozenset({"properties", "$defs", "patternProperties"})
SCHEMA_LISTS = frozenset({"allOf", "anyOf", "oneOf", "prefixItems"})
SCHEMA_VALUES = frozenset({"additionalProperties", "items", "not", "propertyNames", UNEVALUATED})


class SchemaError(Exception):
    pass


def pointer(path):
    return "".join("/" + str(part).replace("~", "~0").replace("/", "~1") for part in path)


def same(left, right):
    if isinstance(left, bool) or isinstance(right, bool):
        return isinstance(left, bool) and isinstance(right, bool) and left == right
    if isinstance(left, (int, float)) and isinstance(right, (int, float)):
        return left == right
    if isinstance(left, list) and isinstance(right, list):
        return len(left) == len(right) and all(same(a, b) for a, b in zip(left, right))
    if isinstance(left, dict) and isinstance(right, dict):
        return left.keys() == right.keys() and all(same(left[key], right[key]) for key in left)
    return type(left) is type(right) and left == right


def is_number(value):
    return isinstance(value, (int, float)) and not isinstance(value, bool)


def is_integer(value):
    if isinstance(value, bool):
        return False
    return isinstance(value, int) or (isinstance(value, float) and value.is_integer())


TYPES = {
    "object": lambda value: isinstance(value, dict),
    "array": lambda value: isinstance(value, list),
    "string": lambda value: isinstance(value, str),
    "number": is_number,
    "integer": is_integer,
    "boolean": lambda value: isinstance(value, bool),
    "null": lambda value: value is None,
}


PATTERNS = {}


def compile_pattern(text):
    compiled = PATTERNS.get(text)
    if compiled is None:
        literal_or_anchor = r"(\\.|\[\^?\]?(?:\\.|[^\\\]])*\])|\$"
        pattern = re.sub(literal_or_anchor, lambda match: match[1] or r"\Z", text, flags=re.DOTALL)
        compiled = re.compile(pattern)
        PATTERNS[text] = compiled
    return compiled


class Validator:
    def __init__(self, schema):
        self.root = schema
        self.check_keywords(schema, ())

    def handler(self, keyword, path):
        if keyword == "$ref":
            return self.check_ref
        handler = getattr(self, "keyword_" + keyword, None)
        if handler is None:
            raise SchemaError(f"{pointer(path + (keyword,))}: unsupported keyword {keyword}")
        return handler

    def check_keywords(self, schema, path):
        if isinstance(schema, bool):
            return
        if not isinstance(schema, dict):
            raise SchemaError(f"{pointer(path) or '/'}: expected a schema object or boolean")
        for keyword, argument in schema.items():
            if keyword not in IGNORED and keyword != UNEVALUATED:
                self.handler(keyword, path)
            subpath = path + (keyword,)
            if keyword in SCHEMA_MAPS:
                if not isinstance(argument, dict):
                    raise SchemaError(f"{pointer(subpath)}: expected a map of schemas")
                for name, subschema in argument.items():
                    location = subpath + (name,)
                    if keyword == "patternProperties":
                        try:
                            compile_pattern(name)
                        except re.error as error:
                            raise SchemaError(f"{pointer(location)}: {error}") from error
                    self.check_keywords(subschema, location)
            elif keyword in SCHEMA_LISTS:
                if not isinstance(argument, list):
                    raise SchemaError(f"{pointer(subpath)}: expected a list of schemas")
                for index, subschema in enumerate(argument):
                    self.check_keywords(subschema, subpath + (index,))
            elif keyword in SCHEMA_VALUES:
                self.check_keywords(argument, subpath)

    def resolve(self, reference):
        if not reference.startswith("#"):
            raise SchemaError(f"only local references are supported: {reference}")
        node = self.root
        for part in reference[1:].split("/")[1:]:
            part = part.replace("~1", "/").replace("~0", "~")
            if not isinstance(node, dict) or part not in node:
                raise SchemaError(f"unresolved reference {reference}")
            node = node[part]
        return node

    def errors(self, instance):
        found, _ = self.check(instance, self.root, ())
        return found

    def is_valid(self, instance):
        return not self.errors(instance)

    def messages(self, instance):
        return [f"{pointer(path) or '/'}: {message}" for path, message in self.errors(instance)]

    def check_reference(self, instance, reference):
        errors, _ = self.check(instance, {"$ref": reference}, ())
        return [(pointer(path), message) for path, message in errors]

    def check(self, instance, schema, path):
        if schema is True:
            return [], set()
        if schema is False:
            return [(path, "no value is allowed")], set()
        found = []
        evaluated = set()
        for keyword, argument in schema.items():
            if keyword in IGNORED or keyword == UNEVALUATED:
                continue
            handler = self.handler(keyword, path)
            errors, names = handler(instance, argument, schema, path)
            found.extend(errors)
            evaluated |= names
        if UNEVALUATED in schema and isinstance(instance, dict):
            for name in instance:
                if name not in evaluated:
                    if schema[UNEVALUATED] is False:
                        found.append((path + (name,), "property is not evaluated by the schema"))
                    else:
                        errors, _ = self.check(instance[name], schema[UNEVALUATED], path + (name,))
                        found.extend(errors)
                    evaluated.add(name)
        return found, evaluated

    def check_ref(self, instance, argument, schema, path):
        return self.check(instance, self.resolve(argument), path)

    def keyword_type(self, instance, argument, schema, path):
        names = argument if isinstance(argument, list) else [argument]
        if any(TYPES[name](instance) for name in names):
            return [], set()
        return [(path, f"expected {' or '.join(names)}")], set()

    def keyword_enum(self, instance, argument, schema, path):
        if any(same(instance, option) for option in argument):
            return [], set()
        return [(path, "is not one of the allowed values")], set()

    def keyword_const(self, instance, argument, schema, path):
        if same(instance, argument):
            return [], set()
        return [(path, f"must equal {json.dumps(argument)}")], set()

    def keyword_minimum(self, instance, argument, schema, path):
        if is_number(instance) and instance < argument:
            return [(path, f"is below {argument}")], set()
        return [], set()

    def keyword_maximum(self, instance, argument, schema, path):
        if is_number(instance) and instance > argument:
            return [(path, f"is above {argument}")], set()
        return [], set()

    def keyword_minLength(self, instance, argument, schema, path):
        if isinstance(instance, str) and len(instance) < argument:
            return [(path, f"is shorter than {argument}")], set()
        return [], set()

    def keyword_maxLength(self, instance, argument, schema, path):
        if isinstance(instance, str) and len(instance) > argument:
            return [(path, f"is longer than {argument}")], set()
        return [], set()

    def keyword_pattern(self, instance, argument, schema, path):
        if isinstance(instance, str) and not compile_pattern(argument).search(instance):
            return [(path, f"does not match {argument}")], set()
        return [], set()

    def keyword_minItems(self, instance, argument, schema, path):
        if isinstance(instance, list) and len(instance) < argument:
            return [(path, f"has fewer than {argument} items")], set()
        return [], set()

    def keyword_maxItems(self, instance, argument, schema, path):
        if isinstance(instance, list) and len(instance) > argument:
            return [(path, f"has more than {argument} items")], set()
        return [], set()

    def keyword_uniqueItems(self, instance, argument, schema, path):
        if argument and isinstance(instance, list):
            for index, item in enumerate(instance):
                if any(same(item, other) for other in instance[:index]):
                    return [(path + (index,), "repeats an earlier item")], set()
        return [], set()

    def keyword_minProperties(self, instance, argument, schema, path):
        if isinstance(instance, dict) and len(instance) < argument:
            return [(path, f"has fewer than {argument} properties")], set()
        return [], set()

    def keyword_maxProperties(self, instance, argument, schema, path):
        if isinstance(instance, dict) and len(instance) > argument:
            return [(path, f"has more than {argument} properties")], set()
        return [], set()

    def keyword_required(self, instance, argument, schema, path):
        if not isinstance(instance, dict):
            return [], set()
        return [
            (path, f"is missing {name}") for name in argument if name not in instance
        ], set()

    def keyword_properties(self, instance, argument, schema, path):
        if not isinstance(instance, dict):
            return [], set()
        found = []
        names = set()
        for name, subschema in argument.items():
            if name in instance:
                errors, _ = self.check(instance[name], subschema, path + (name,))
                found.extend(errors)
                names.add(name)
        return found, names

    def keyword_patternProperties(self, instance, argument, schema, path):
        if not isinstance(instance, dict):
            return [], set()
        found = []
        names = set()
        for pattern, subschema in argument.items():
            regex = compile_pattern(pattern)
            for name, value in instance.items():
                if regex.search(name):
                    errors, _ = self.check(value, subschema, path + (name,))
                    found.extend(errors)
                    names.add(name)
        return found, names

    def keyword_additionalProperties(self, instance, argument, schema, path):
        if not isinstance(instance, dict):
            return [], set()
        declared = set(schema.get("properties", {}))
        patterns = [compile_pattern(pattern) for pattern in schema.get("patternProperties", {})]
        found = []
        names = set()
        for name, value in instance.items():
            if name in declared or any(pattern.search(name) for pattern in patterns):
                continue
            names.add(name)
            if argument is False:
                found.append((path + (name,), "is not an allowed property"))
            else:
                errors, _ = self.check(value, argument, path + (name,))
                found.extend(errors)
        return found, names

    def keyword_propertyNames(self, instance, argument, schema, path):
        if not isinstance(instance, dict):
            return [], set()
        found = []
        for name in instance:
            errors, _ = self.check(name, argument, path + (name,))
            if errors:
                found.append((path + (name,), "is not an allowed property name"))
        return found, set()

    def keyword_prefixItems(self, instance, argument, schema, path):
        if not isinstance(instance, list):
            return [], set()
        found = []
        for index, subschema in enumerate(argument[:len(instance)]):
            errors, _ = self.check(instance[index], subschema, path + (index,))
            found.extend(errors)
        return found, set()

    def keyword_items(self, instance, argument, schema, path):
        if not isinstance(instance, list):
            return [], set()
        found = []
        for index in range(len(schema.get("prefixItems", [])), len(instance)):
            errors, _ = self.check(instance[index], argument, path + (index,))
            found.extend(errors)
        return found, set()

    def keyword_allOf(self, instance, argument, schema, path):
        found = []
        names = set()
        for subschema in argument:
            errors, evaluated = self.check(instance, subschema, path)
            found.extend(errors)
            names |= evaluated
        return found, names

    def keyword_anyOf(self, instance, argument, schema, path):
        names = set()
        matched = False
        for subschema in argument:
            errors, evaluated = self.check(instance, subschema, path)
            if not errors:
                matched = True
                names |= evaluated
        if matched:
            return [], names
        return [(path, "matches none of the alternatives")], set()

    def keyword_oneOf(self, instance, argument, schema, path):
        matches = []
        for subschema in argument:
            errors, evaluated = self.check(instance, subschema, path)
            if not errors:
                matches.append(evaluated)
        if len(matches) == 1:
            return [], matches[0]
        if not matches:
            return [(path, "matches none of the alternatives")], set()
        return [(path, "matches more than one alternative")], set()

    def keyword_not(self, instance, argument, schema, path):
        errors, _ = self.check(instance, argument, path)
        if errors:
            return [], set()
        return [(path, "matches a schema it must not match")], set()
