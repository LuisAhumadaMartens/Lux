import Foundation
import SwiftUI

public struct LuxUIIcons: Sendable {
    private let bundle: Bundle
    private let assets: [String: String]

    public init?(bundle: Bundle) {
        guard let url = bundle.url(forResource: "icon_tokens", withExtension: "json"),
              let data = try? Data(contentsOf: url),
              let assets = try? JSONDecoder().decode([String: String].self, from: data) else {
            return nil
        }
        self.bundle = bundle
        self.assets = assets
    }

    public func image(for token: String) -> Image? {
        guard let name = assets[token] else { return nil }
        return Image(name, bundle: bundle)
    }

    public func contains(_ token: String) -> Bool {
        assets[token] != nil
    }
}
