import { repository, siteUrl } from "../site.mjs";
import { languages, localeRoot, translator } from "./languages.mjs";

const author = { "@type": "Person", name: "Luis Ahumada Martens", url: "https://github.com/LuisAhumadaMartens" };
const address = path => new URL(path, siteUrl).href;
const site = address("#website");

export function homeData(lang, description) {
  const { tag } = languages.find(item => item.id === lang);
  return [
    { "@type": "WebSite", "@id": site, name: "Lux", alternateName: ["Lux player", siteUrl.host], url: siteUrl.href, inLanguage: languages.map(item => item.tag) },
    {
      "@type": ["SoftwareApplication", "SoftwareSourceCode"], name: "Lux", description, url: address(localeRoot(lang)), inLanguage: tag,
      applicationCategory: "MultimediaApplication", operatingSystem: "Web, macOS, Linux", isAccessibleForFree: true,
      offers: { "@type": "Offer", price: "0", priceCurrency: "USD" },
      image: address("icon-512.png"), codeRepository: repository, programmingLanguage: ["C++", "JavaScript"],
      license: "https://www.apache.org/licenses/LICENSE-2.0", author
    }
  ];
}

export function guideData({ lang, title, description, path }) {
  const t = translator(lang);
  const root = localeRoot(lang);
  const crumbs = [["Lux", root], [t("Docs"), root + "guides/start/"], [title, root + path]];
  return [
    { "@type": "TechArticle", headline: title, description, url: address(root + path), inLanguage: languages.find(item => item.id === lang).tag, author, isPartOf: { "@id": site } },
    { "@type": "BreadcrumbList", itemListElement: crumbs.map(([name, href], i) => ({ "@type": "ListItem", position: i + 1, name, item: address(href) })) }
  ];
}

export const jsonLd = graph => JSON.stringify({ "@context": "https://schema.org", "@graph": graph }).replaceAll("<", "\\u003c");
