import { readFileSync } from "node:fs";
import { join } from "node:path";
import { repositoryRoot } from "../docs.mjs";
import { repository, repositoryBranch } from "../site.mjs";

function dedent(lines) {
  const margins = lines.filter((line) => line.trim() !== "").map((line) => /^ */.exec(line)[0].length);
  const margin = Math.min(...margins);
  return lines.map((line) => line.slice(margin));
}

export function excerpt(file, ranges, root = repositoryRoot) {
  const lines = readFileSync(join(root, file), "utf8").split("\n");
  return ranges.map(([first, count = 1]) => {
    const at = lines.findIndex((line) => line.trim() === first);
    if (at === -1) {
      throw new Error(`${file} no longer contains the line "${first}" that the homepage shows`);
    }
    return dedent(lines.slice(at, at + count)).join("\n");
  }).join("\n\n");
}

const source = (path) => `${repository}/blob/${repositoryBranch}/${path}`;
const folder = (path) => `${repository}/tree/${repositoryBranch}/${path}`;
const web = "test/consumer/examples/web";
const android = "antumbra/apps/android-sample/src/main/kotlin/cat/lux/sample/MainActivity.kt";
const cpp = "test/consumer/examples/play_file.cc";

export function examples(root = repositoryRoot) {
  return [
    {
      label: "Web", status: "Plays today", guide: "web", href: folder(web),
      description: "A page with one player element. The demo on this site is a second, larger example.",
      code: excerpt(`${web}/embed.html`, [['<lux-player id="player" controls></lux-player>']], root) + "\n\n" +
        excerpt(`${web}/embed.mjs`, [["const player = LuxPlayer.create(loaded.module, { video: element.videoElement });", 3]], root),
    },
    {
      label: "Apple", status: "In development", guide: "apple", href: folder("antumbra/apps/apple-sample"),
      description: "One SwiftUI sample app for iPhone, iPad and Apple TV, with subtitles, AirPlay and picture in picture.",
      code: excerpt("tools/apple/swiftpm-consumer/Tests/LuxConsumerTests/PlaybackExample.swift", [
        ["try player.setSource(source)"], ["try player.load()", 2],
      ], root) + "\n\n" + excerpt("antumbra/apps/apple-sample/Sources/PlayerScreen.swift", [["LuxPlayerView(", 3]], root),
    },
    {
      label: "Android", status: "In development", guide: null, href: folder("antumbra/apps/android-sample"),
      description: "One Kotlin sample app that changes its layout for phones and televisions.",
      code: excerpt(android, [
        ["player = LuxPlayer()", 2], ["playerView = LuxPlayerComposeView(this).apply {", 4], ["player.source = address.toString()", 2],
      ], root),
    },
    {
      label: "Desktop", status: "Plays today", guide: "cpp-cmake", href: source(cpp),
      description: "A small C++ program that plays a file from start to end.",
      code: excerpt(cpp, [
        ["auto player = umbra::player::Player::Create(std::move(options));"], ["player->set_src(argv[1]);", 2],
        ["player->Play([](const umbra::player::PlayResult&) {});"],
      ], root),
    },
    {
      label: "CLI", status: "Plays today", guide: "lux-cli", href: folder("antumbra/apps/lux-cli"),
      description: "The desktop player. Give it a file or an address and it opens a window.",
      code: excerpt("docs/apps/lux-cli.md", [["lux-cli movie.mkv", 2]], root),
    },
  ];
}
