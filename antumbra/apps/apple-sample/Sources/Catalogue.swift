import Foundation

struct CatalogueEntry: Decodable, Hashable, Identifiable {
    let id: String
    let title: String
    let url: String
    let tags: [String]
    let attribution: String

    static func address(_ url: String) -> CatalogueEntry {
        CatalogueEntry(id: url, title: url, url: url, tags: [], attribution: "")
    }
}

enum Catalogue {
    static func bundled() -> [CatalogueEntry] {
        guard let url = Bundle.main.url(forResource: "catalogue", withExtension: "json"),
              let data = try? Data(contentsOf: url),
              let entries = try? JSONDecoder().decode([CatalogueEntry].self, from: data) else {
            return []
        }
        return entries
    }

    static func entries(reporting: Bool) -> [CatalogueEntry] {
        let entries = bundled()
        #if targetEnvironment(simulator)
        if reporting,
           let address = ProcessInfo.processInfo.environment["LUX_SAMPLE_CATALOGUE_FIXTURE_URL"],
           let url = URLComponents(string: address),
           url.scheme == "http", url.host == "127.0.0.1", url.port != nil {
            let fixture = CatalogueEntry(
                id: "ui-smoke-fixture", title: "Playback smoke fixture", url: address,
                tags: [], attribution: ""
            )
            return [fixture] + entries
        }
        #endif
        return entries
    }
}
