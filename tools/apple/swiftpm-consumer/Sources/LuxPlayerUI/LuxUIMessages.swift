import Foundation

public struct LuxUIMessages: Sendable {
    private let languages: [String]
    public let isRightToLeft: Bool
    private let catalogue: [String: [String: String]]

    public init(locale: Locale = .current) {
        self.init(locale: locale, catalogue: UiStringCatalogue.messages)
    }

    init(locale: Locale, catalogue: [String: [String: String]]) {
        self.isRightToLeft = locale.language.characterDirection == .rightToLeft
        var languages: [String] = []
        let identifier = locale.identifier(.bcp47)
        if !identifier.isEmpty {
            languages.append(identifier)
        }
        if let code = locale.language.languageCode?.identifier, !languages.contains(code) {
            languages.append(code)
        }
        if !languages.contains("en") {
            languages.append("en")
        }
        self.languages = languages
        self.catalogue = catalogue
    }

    public var language: String {
        languages.first { language in catalogue.values.contains { $0[language] != nil } } ?? "en"
    }

    public func string(for key: String, args: [String: LuxUITextArgument] = [:]) -> String {
        guard let translations = catalogue[key] else { return key }
        for candidate in languages {
            if let template = translations[candidate] {
                return Self.render(template, args: args, language: candidate)
            }
        }
        return key
    }

    public func string(for text: LuxUIText) -> String {
        string(for: text.key, args: text.args)
    }

    static func render(_ template: String, args: [String: LuxUITextArgument], language: String) -> String {
        var parser = Parser(characters: Array(template), args: args, language: language)
        return parser.parseText(until: nil, pluralValue: nil)
    }

    private struct Parser {
        let characters: [Character]
        let args: [String: LuxUITextArgument]
        let language: String
        var index = 0

        init(characters: [Character], args: [String: LuxUITextArgument], language: String) {
            self.characters = characters
            self.args = args
            self.language = language
        }

        mutating func parseText(until terminator: Character?, pluralValue: Double?) -> String {
            var output = ""
            while index < characters.count {
                let character = characters[index]
                if character == terminator {
                    return output
                }
                if character == "{" {
                    index += 1
                    output += parseArgument()
                } else if character == "#", let pluralValue {
                    output += Self.format(pluralValue)
                    index += 1
                } else {
                    output.append(character)
                    index += 1
                }
            }
            return output
        }

        mutating func parseArgument() -> String {
            let name = readToken(stopping: [",", "}"])
            if consume("}") {
                return args[name]?.text ?? ""
            }
            _ = consume(",")
            let kind = readToken(stopping: [",", "}"])
            _ = consume(",")
            var branches: [(selector: String, body: String)] = []
            while index < characters.count {
                skipSpaces()
                if consume("}") {
                    break
                }
                let selector = readToken(stopping: ["{", "}"])
                guard consume("{") else { break }
                let numeric = args[name]?.numeric
                let body = parseText(until: "}", pluralValue: kind == "plural" ? numeric : nil)
                _ = consume("}")
                branches.append((selector, body))
            }
            return choose(kind: kind, name: name, branches: branches)
        }

        func choose(kind: String, name: String, branches: [(selector: String, body: String)]) -> String {
            let other = branches.first { $0.selector == "other" }?.body ?? ""
            guard let argument = args[name] else { return other }
            switch kind {
            case "plural":
                guard let value = argument.numeric else { return other }
                if let exact = branches.first(where: { $0.selector == "=" + Self.format(value) }) {
                    return exact.body
                }
                let category = Self.pluralCategory(value, language: language)
                return branches.first { $0.selector == category }?.body ?? other
            case "select":
                return branches.first { $0.selector == argument.text }?.body ?? other
            default:
                return other
            }
        }

        mutating func readToken(stopping stops: Set<Character>) -> String {
            skipSpaces()
            var token = ""
            while index < characters.count, !stops.contains(characters[index]) {
                token.append(characters[index])
                index += 1
            }
            return token.trimmingCharacters(in: .whitespaces)
        }

        mutating func skipSpaces() {
            while index < characters.count, characters[index].isWhitespace {
                index += 1
            }
        }

        mutating func consume(_ character: Character) -> Bool {
            skipSpaces()
            if index < characters.count, characters[index] == character {
                index += 1
                return true
            }
            return false
        }

        static func format(_ value: Double) -> String {
            value == value.rounded() && abs(value) < 1e15 ? String(Int64(value)) : String(value)
        }

        static func pluralCategory(_ value: Double, language: String) -> String {
            let code = language.split(separator: "-").first.map(String.init) ?? language
            guard value == value.rounded() else { return "other" }
            let integer = Int64(abs(value))
            switch code {
            case "en", "es", "ca":
                return integer == 1 ? "one" : "other"
            case "ru":
                let lastDigit = integer % 10
                let lastTwo = integer % 100
                if lastDigit == 1 && lastTwo != 11 {
                    return "one"
                }
                if (2...4).contains(lastDigit) && !(12...14).contains(lastTwo) {
                    return "few"
                }
                return "many"
            default:
                return "other"
            }
        }
    }
}
