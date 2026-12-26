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
}
