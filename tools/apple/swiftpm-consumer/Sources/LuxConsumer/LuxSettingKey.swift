public struct LuxSettingKey<Value: Sendable>: Sendable {
    public let name: String
    public let allowedValues: String

    let decode: @Sendable (String) -> Value?
    let encode: @Sendable (Value) -> String?

    var rejection: LuxSettingError {
        LuxSettingError(key: name, allowedValues: allowedValues)
    }
}

public struct LuxSettingError: Error, Sendable, Equatable {
    public let key: String
    public let allowedValues: String

    public init(key: String, allowedValues: String) {
        self.key = key
        self.allowedValues = allowedValues
    }
}

extension LuxSettingKey where Value == Bool {
    static func boolean(_ name: String, allowedValues: String) -> Self {
        Self(name: name, allowedValues: allowedValues, decode: { Bool($0) }, encode: { String($0) })
    }
}

extension LuxSettingKey where Value == Int {
    static func integer(_ name: String, allowedValues: String) -> Self {
        Self(name: name, allowedValues: allowedValues, decode: { Int($0) }, encode: { String($0) })
    }
}

extension LuxSettingKey where Value == Double {
    static func number(_ name: String, allowedValues: String) -> Self {
        Self(name: name, allowedValues: allowedValues, decode: { Double($0) }, encode: { String($0) })
    }
}

extension LuxSettingKey where Value == String {
    static func text(_ name: String, allowedValues: String) -> Self {
        Self(name: name, allowedValues: allowedValues, decode: { $0 }, encode: { $0 })
    }
}

extension LuxSettingKey where Value == [String] {
    static func list(_ name: String, allowedValues: String) -> Self {
        Self(
            name: name,
            allowedValues: allowedValues,
            decode: { text in
                text.isEmpty ? [] : text.split(separator: ",", omittingEmptySubsequences: false).map(String.init)
            },
            encode: { elements in
                guard elements.allSatisfy({ !$0.isEmpty && !$0.contains(",") }) else { return nil }
                return elements.joined(separator: ",")
            }
        )
    }
}

extension LuxSettingKey where Value: RawRepresentable, Value.RawValue == String {
    static func enumeration(_ name: String, allowedValues: String) -> Self {
        Self(name: name, allowedValues: allowedValues, decode: { Value(rawValue: $0) }, encode: { $0.rawValue })
    }
}

extension LuxPlayer {
    public func setting<Value>(for key: LuxSettingKey<Value>) throws -> Value {
        let text: String = try setting(for: key.name)
        guard let value = key.decode(text) else { throw LuxError.unsupported }
        return value
    }

    public func setSetting<Value>(_ value: Value, for key: LuxSettingKey<Value>) throws {
        try write(value, to: key) { try setSetting($0, for: key.name) }
    }

    public func setAppSetting<Value>(_ value: Value, for key: LuxSettingKey<Value>) throws {
        try write(value, to: key) { try setAppSetting($0, for: key.name) }
    }

    public func resetUserSetting<Value>(for key: LuxSettingKey<Value>) throws {
        try resetUserSetting(for: key.name)
    }

    private func write<Value>(_ value: Value, to key: LuxSettingKey<Value>, using store: (String) throws -> Void) throws {
        guard let text = key.encode(value) else { throw key.rejection }
        do {
            try store(text)
        } catch LuxError.invalidArgument {
            throw key.rejection
        }
    }
}
