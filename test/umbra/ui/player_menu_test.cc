#include "umbra/ui/player_menu.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "gtest/gtest.h"
#include "umbra/ui/types.h"
#include "umbra/ui/ui_player.h"

namespace umbra::ui {
namespace {

TrackCatalogue Catalogue() {
  TrackCatalogue tracks;
  tracks.audio = {
      {.id = "a1", .label = "English", .language = "en", .selected = true},
      {.id = "a2", .label = "", .language = "es", .selected = false},
      {.id = "a3", .label = "", .language = "", .selected = false}};
  tracks.quality = {
      {.id = "v1", .label = "", .height = 720, .bitrate_bps = 2'500'000},
      {.id = "v2", .label = "", .height = 720, .bitrate_bps = 4'000'000},
      {.id = "v3", .label = "", .height = 0, .bitrate_bps = 640'000},
      {.id = "v4", .label = "Source", .height = 0, .bitrate_bps = 0},
      {.id = "v5", .label = "", .height = 0, .bitrate_bps = 0}};
  return tracks;
}

std::string Text(const MenuNode& node) {
  return std::get<std::string>(node.label_args.at(0).value);
}

TEST(PlayerMenuTest, ListsASubmenuOnlyWhenThereIsAChoice) {
  const auto empty = BuildPlayerMenu({}, "");
  ASSERT_EQ(empty->children.size(), 1U);
  EXPECT_EQ(empty->children[0].id, "speed");
  TrackCatalogue single;
  single.audio = {{.id = "a", .label = "", .language = "", .selected = true}};
  single.quality = {{.id = "v", .label = "", .height = 0, .bitrate_bps = 0}};
  const auto one = BuildPlayerMenu(single, "");
  ASSERT_EQ(one->children.size(), 1U);
  EXPECT_EQ(one->children[0].id, "speed");
  const auto menu = BuildPlayerMenu(Catalogue(), "");
  ASSERT_EQ(menu->children.size(), 3U);
  EXPECT_EQ(menu->children[0].label_key, "menu.audio");
  EXPECT_EQ(menu->children[0].kind, MenuItemKind::kSubmenu);
  EXPECT_EQ(menu->children[1].label_key, "menu.quality");
  EXPECT_EQ(menu->children[2].label_key, "menu.speed");
}

TEST(PlayerMenuTest, AThemedMenuStartsWithQualityAndNamesSubtitles) {
  TrackCatalogue tracks = Catalogue();
  tracks.text = {{.id = "t1",
                  .label = "English",
                  .language = "en",
                  .kind = TextOptionKind::kSubtitles,
                  .showing = false}};
  const auto menu = BuildPlayerMenu(tracks, "", {}, false, true);
  ASSERT_EQ(menu->children.size(), 4U);
  EXPECT_EQ(menu->children[0].label_key, "menu.quality");
  EXPECT_EQ(menu->children[1].label_key, "menu.audio");
  EXPECT_EQ(menu->children[2].id, "captions");
  EXPECT_EQ(menu->children[2].label_key, "menu.subtitles");
  EXPECT_EQ(menu->children[3].label_key, "menu.speed");
}

TEST(PlayerMenuTest, AThemedMenuListsTheHighestResolutionFirst) {
  TrackCatalogue tracks;
  tracks.quality = {{.id = "a", .label = "", .height = 360},
                    {.id = "b", .label = "", .height = 1080},
                    {.id = "c", .label = "", .height = 720}};
  const auto order = [&tracks](bool themed) {
    std::vector<std::string> ids;
    const auto root = BuildPlayerMenu(tracks, "", {}, false, themed);
    for (const MenuNode& child : root->children.front().children) {
      ids.push_back(child.id);
    }
    return ids;
  };
  EXPECT_EQ(order(true),
            (std::vector<std::string>{"quality:auto", "quality:track:b",
                                      "quality:track:c", "quality:track:a"}));
  EXPECT_EQ(order(false),
            (std::vector<std::string>{"quality:auto", "quality:track:a",
                                      "quality:track:b", "quality:track:c"}));
}

TEST(PlayerMenuTest, LabelsAudioByLabelThenLanguageThenIdentifier) {
  const auto menu = BuildPlayerMenu(Catalogue(), "");
  const MenuNode& audio = menu->children[0];
  ASSERT_EQ(audio.children.size(), 3U);
  EXPECT_EQ(audio.children[0].id, "audio:a1");
  EXPECT_EQ(audio.children[0].label_key, "menu.literal");
  EXPECT_EQ(Text(audio.children[0]), "English");
  EXPECT_TRUE(audio.children[0].selected);
  EXPECT_EQ(Text(audio.children[1]), "es");
  EXPECT_FALSE(audio.children[1].selected);
  EXPECT_EQ(Text(audio.children[2]), "a3");
}

TEST(PlayerMenuTest, ListsEachResolutionOnce) {
  const auto menu = BuildPlayerMenu(Catalogue(), "");
  const MenuNode& quality = menu->children[1];
  ASSERT_EQ(quality.children.size(), 5U);
  EXPECT_EQ(quality.children[0].id, "quality:auto");
  EXPECT_EQ(quality.children[0].label_key, "menu.quality.auto");
  EXPECT_TRUE(quality.children[0].selected);
  EXPECT_EQ(quality.children[1].id, "quality:track:v2");
  EXPECT_EQ(Text(quality.children[1]), "720p");
  EXPECT_EQ(Text(quality.children[2]), "640 kbps");
  EXPECT_EQ(Text(quality.children[3]), "Source");
  EXPECT_EQ(Text(quality.children[4]), "v5");
}

TEST(PlayerMenuTest, AManualQualityReplacesAutomaticOnlyWhileItExists) {
  const auto manual = BuildPlayerMenu(Catalogue(), "v2");
  EXPECT_FALSE(manual->children[1].children[0].selected);
  EXPECT_TRUE(manual->children[1].children[1].selected);
  const auto stale = BuildPlayerMenu(Catalogue(), "gone");
  EXPECT_TRUE(stale->children[1].children[0].selected);
}

TEST(PlayerMenuTest, ParsesItsOwnItemIdentifiers) {
  EXPECT_EQ(ParsePlayerMenuChoice("quality:auto"),
            (PlayerMenuChoice{.action = PlayerMenuAction::kAutomaticQuality,
                              .track_id = "",
                              .rate = 0}));
  EXPECT_EQ(ParsePlayerMenuChoice("audio:a:1"),
            (PlayerMenuChoice{.action = PlayerMenuAction::kSelectAudio,
                              .track_id = "a:1",
                              .rate = 0}));
  EXPECT_EQ(ParsePlayerMenuChoice("quality:track:v2"),
            (PlayerMenuChoice{.action = PlayerMenuAction::kSelectQuality,
                              .track_id = "v2",
                              .rate = 0}));
  EXPECT_EQ(
      ParsePlayerMenuChoice("captions:off"),
      (PlayerMenuChoice{
          .action = PlayerMenuAction::kHideText, .track_id = "", .rate = 0}));
  EXPECT_EQ(ParsePlayerMenuChoice("captions:track:t:1"),
            (PlayerMenuChoice{.action = PlayerMenuAction::kSelectText,
                              .track_id = "t:1",
                              .rate = 0}));
  EXPECT_EQ(
      ParsePlayerMenuChoice("speed:1.25"),
      (PlayerMenuChoice{
          .action = PlayerMenuAction::kSetRate, .track_id = "", .rate = 1.25}));
  EXPECT_EQ(ParsePlayerMenuChoice("audio:").action, PlayerMenuAction::kNone);
  EXPECT_EQ(ParsePlayerMenuChoice("quality:track:").action,
            PlayerMenuAction::kNone);
  EXPECT_EQ(ParsePlayerMenuChoice("captions:track:").action,
            PlayerMenuAction::kNone);
  EXPECT_EQ(ParsePlayerMenuChoice("speed:3").action, PlayerMenuAction::kNone);
  EXPECT_EQ(ParsePlayerMenuChoice("speed:").action, PlayerMenuAction::kNone);
  EXPECT_EQ(ParsePlayerMenuChoice("").action, PlayerMenuAction::kNone);
}

TrackCatalogue WithText() {
  TrackCatalogue tracks;
  tracks.text = {{.id = "t1",
                  .label = "English",
                  .language = "en",
                  .kind = TextOptionKind::kSubtitles,
                  .showing = false},
                 {.id = "t2",
                  .label = "",
                  .language = "es",
                  .kind = TextOptionKind::kCaptions,
                  .showing = false},
                 {.id = "t3",
                  .label = "",
                  .language = "",
                  .kind = TextOptionKind::kSubtitles,
                  .showing = false}};
  return tracks;
}

TEST(PlayerMenuTest, ListsCaptionsOnlyWhenATextTrackExists) {
  const auto without = BuildPlayerMenu({}, "");
  for (const MenuNode& node : without->children) {
    EXPECT_NE(node.id, "captions");
  }
  const auto menu = BuildPlayerMenu(WithText(), "");
  ASSERT_EQ(menu->children.size(), 2U);
  EXPECT_EQ(menu->children[0].id, "captions");
  EXPECT_EQ(menu->children[0].label_key, "menu.captions");
  EXPECT_EQ(menu->children[0].kind, MenuItemKind::kSubmenu);
  EXPECT_EQ(menu->children[1].id, "speed");
}

TEST(PlayerMenuTest, CaptionsOfferOffAndOneItemPerTrack) {
  const auto menu = BuildPlayerMenu(WithText(), "");
  const MenuNode& captions = menu->children[0];
  ASSERT_EQ(captions.children.size(), 4U);
  EXPECT_EQ(captions.children[0].id, "captions:off");
  EXPECT_EQ(captions.children[0].label_key, "menu.captions.off");
  EXPECT_TRUE(captions.children[0].selected);
  EXPECT_EQ(captions.children[1].id, "captions:track:t1");
  EXPECT_EQ(captions.children[1].label_key, "menu.literal");
  EXPECT_EQ(Text(captions.children[1]), "English");
  EXPECT_EQ(Text(captions.children[2]), "es");
  EXPECT_EQ(Text(captions.children[3]), "t3");
  for (std::size_t index = 1; index < captions.children.size(); ++index) {
    EXPECT_FALSE(captions.children[index].selected);
  }
}

TEST(PlayerMenuTest, ACaptionTrackShowingReplacesOff) {
  TrackCatalogue tracks = WithText();
  tracks.text[1].showing = true;
  const auto menu = BuildPlayerMenu(tracks, "");
  const MenuNode& captions = menu->children[0];
  EXPECT_FALSE(captions.children[0].selected);
  EXPECT_FALSE(captions.children[1].selected);
  EXPECT_TRUE(captions.children[2].selected);
  EXPECT_FALSE(captions.children[3].selected);
}

TEST(PlayerMenuTest, SpeedListsSixRatesAndSelectsTheCurrentOne) {
  const auto normal = BuildPlayerMenu({}, "");
  const MenuNode& speed = normal->children.back();
  EXPECT_EQ(speed.id, "speed");
  EXPECT_EQ(speed.label_key, "menu.speed");
  ASSERT_EQ(speed.children.size(), 6U);
  const std::array<std::string, 6> ids{"speed:0.5",  "speed:0.75", "speed:1",
                                       "speed:1.25", "speed:1.5",  "speed:2"};
  for (std::size_t index = 0; index < ids.size(); ++index) {
    EXPECT_EQ(speed.children[index].id, ids.at(index));
    EXPECT_EQ(speed.children[index].selected, index == 2U);
  }
  EXPECT_EQ(speed.children[2].label_key, "menu.speed.normal");
  EXPECT_TRUE(speed.children[2].label_args.empty());
  EXPECT_EQ(speed.children[0].label_key, "menu.literal");
  EXPECT_EQ(Text(speed.children[0]), "0.5\u00d7");
  EXPECT_EQ(Text(speed.children[5]), "2\u00d7");
  TrackCatalogue fast;
  fast.rate = 1.5;
  const auto menu = BuildPlayerMenu(fast, "");
  const MenuNode& chosen = menu->children.back();
  for (std::size_t index = 0; index < chosen.children.size(); ++index) {
    EXPECT_EQ(chosen.children[index].selected, index == 4U);
  }
}

TEST(PlayerMenuTest, ARateOutsideTheListSelectsNoSpeed) {
  TrackCatalogue odd;
  odd.rate = 1.1;
  const auto menu = BuildPlayerMenu(odd, "");
  for (const MenuNode& item : menu->children.back().children) {
    EXPECT_FALSE(item.selected);
  }
}

std::vector<std::string> ThemedSpeeds(double rate) {
  TrackCatalogue tracks;
  tracks.rate = rate;
  const auto menu = BuildPlayerMenu(tracks, "", {}, false, true);
  std::vector<std::string> labels;
  for (const MenuNode& item : menu->children.back().children) {
    labels.push_back((item.selected ? "*" : "") + Text(item));
  }
  return labels;
}

TEST(PlayerMenuTest, AThemedMenuListsFiveSpeedsAndTheOneAnAppHasSet) {
  using Labels = std::vector<std::string>;
  EXPECT_EQ(ThemedSpeeds(1), (Labels{"0.5\u00d7", "*1\u00d7", "1.25\u00d7",
                                     "1.5\u00d7", "2\u00d7"}));
  EXPECT_EQ(ThemedSpeeds(0.75), (Labels{"0.5\u00d7", "*0.75\u00d7", "1\u00d7",
                                        "1.25\u00d7", "1.5\u00d7", "2\u00d7"}));
  EXPECT_EQ(ThemedSpeeds(3), (Labels{"0.5\u00d7", "1\u00d7", "1.25\u00d7",
                                     "1.5\u00d7", "2\u00d7", "*3\u00d7"}));
  EXPECT_EQ(ThemedSpeeds(4.0 / 3).at(3), "*1.33\u00d7");
  EXPECT_EQ(ThemedSpeeds(0).size(), 5U);
}

TEST(PlayerMenuTest, AThemedMuteRowNamesWhatItDoes) {
  for (const bool themed : {false, true}) {
    const auto muted = BuildPlayerMenu(
        {}, "", {.picture_in_picture = false, .mute = true, .muted = true},
        false, themed);
    EXPECT_EQ(muted->children.back().label_key,
              themed ? "control.unmute" : "control.mute");
    EXPECT_EQ(muted->children.back().selected, !themed);
    const auto loud = BuildPlayerMenu(
        {}, "", {.picture_in_picture = false, .mute = true, .muted = false},
        false, themed);
    EXPECT_EQ(loud->children.back().label_key, "control.mute");
    EXPECT_FALSE(loud->children.back().selected);
  }
}

TEST(PlayerMenuTest, QualityLabelPrefersHeightThenBitrateThenLabel) {
  EXPECT_EQ(
      QualityLabel({.id = "x", .label = "L", .height = 1080, .bitrate_bps = 1}),
      "1080p");
  EXPECT_EQ(
      QualityLabel(
          {.id = "x", .label = "L", .height = 0, .bitrate_bps = 12'340'000}),
      "12.3 Mbps");
  EXPECT_EQ(
      QualityLabel({.id = "x", .label = "L", .height = 0, .bitrate_bps = 0}),
      "L");
}

TrackCatalogue Variants() {
  TrackCatalogue tracks;
  std::int64_t bitrate = 1'000'000;
  for (const std::int32_t height : {1080, 720}) {
    for (const QualityCodec codec : {QualityCodec::kHevc, QualityCodec::kAv1}) {
      for (const QualityRange range :
           {QualityRange::kSdr, QualityRange::kPq, QualityRange::kHlg}) {
        tracks.quality.push_back(
            {.id = std::to_string(height) + "-" +
                   std::to_string(static_cast<int>(codec)) + "-" +
                   std::to_string(static_cast<int>(range)),
             .label = "",
             .height = height,
             .bitrate_bps = bitrate += 1000,
             .width = height * 16 / 9,
             .frame_rate = 30,
             .codec = codec,
             .range = range,
             .playable = true,
             .current = false});
      }
    }
  }
  return tracks;
}

const MenuNode* Find(const MenuNode& root, std::string_view id) {
  for (const MenuNode& child : root.children) {
    if (child.id == id) {
      return &child;
    }
  }
  return nullptr;
}

std::string VariantId(std::int32_t height, QualityCodec codec,
                      QualityRange range) {
  return std::to_string(height) + "-" +
         std::to_string(static_cast<int>(codec)) + "-" +
         std::to_string(static_cast<int>(range));
}

TEST(PlayerMenuTest, OffersOneRowPerResolutionForManyCodecsAndRanges) {
  TrackCatalogue tracks = Variants();
  tracks.quality[1].current = true;
  const auto menu = BuildPlayerMenu(tracks, "");
  const MenuNode* quality = Find(*menu, "quality");
  ASSERT_NE(quality, nullptr);
  ASSERT_EQ(quality->children.size(), 3U);
  EXPECT_EQ(Text(quality->children[1]), "1080p");
  EXPECT_EQ(Text(quality->children[2]), "720p");
  ASSERT_TRUE(quality->children[0].video.has_value());
  EXPECT_EQ(quality->children[0].video->height, 1080);
  EXPECT_EQ(quality->children[0].video->range, QualityRange::kPq);
  ASSERT_TRUE(quality->children[1].video.has_value());
  EXPECT_EQ(quality->children[1].video->codec, QualityCodec::kAv1);
  EXPECT_EQ(quality->children[1].video->range, QualityRange::kSdr);
  EXPECT_EQ(quality->children[1].video->width, 1920);
  EXPECT_EQ(quality->children[1].video->frame_rate, 30);
}

TEST(PlayerMenuTest, PicksTheVariantTheDisplayAndThePreferenceAskFor) {
  TrackCatalogue tracks = Variants();
  const std::string any =
      VariantId(1080, QualityCodec::kHevc, QualityRange::kSdr);
  EXPECT_EQ(BestVariantId(tracks, any, false),
            VariantId(1080, QualityCodec::kAv1, QualityRange::kSdr));
  EXPECT_EQ(BestVariantId(tracks, any, true),
            VariantId(1080, QualityCodec::kAv1, QualityRange::kHlg));
  tracks.hdr_output_allowed = false;
  EXPECT_EQ(BestVariantId(tracks, any, true),
            VariantId(1080, QualityCodec::kAv1, QualityRange::kSdr));
  tracks.video = {.range = RangePreference::kHdr, .codec = QualityCodec::kHevc};
  EXPECT_EQ(BestVariantId(tracks, any, false),
            VariantId(1080, QualityCodec::kHevc, QualityRange::kHlg));
  EXPECT_EQ(BestVariantId(tracks, "absent", false), "absent");
}

TEST(PlayerMenuTest, PassesOverVariantsTheDeviceCannotPlay) {
  TrackCatalogue tracks = Variants();
  for (QualityOption& option : tracks.quality) {
    option.playable =
        option.height == 720 && option.codec == QualityCodec::kHevc;
  }
  const auto menu = BuildPlayerMenu(tracks, "");
  EXPECT_EQ(Find(*menu, "quality"), nullptr);
  EXPECT_EQ(Find(*menu, "codec"), nullptr);
  EXPECT_NE(Find(*menu, "picture"), nullptr);
}

TEST(PlayerMenuTest, OffersPictureAndCodecOnlyWhenThereIsAChoice) {
  TrackCatalogue tracks = Variants();
  tracks.video = {.range = RangePreference::kSdr, .codec = QualityCodec::kAv1};
  const auto menu = BuildPlayerMenu(tracks, "");
  const MenuNode* picture = Find(*menu, "picture");
  ASSERT_NE(picture, nullptr);
  EXPECT_EQ(picture->label_key, "menu.picture");
  ASSERT_EQ(picture->children.size(), 3U);
  EXPECT_EQ(picture->children[1].id, "picture:hdr");
  EXPECT_EQ(Text(picture->children[1]), "HDR");
  EXPECT_TRUE(picture->children[2].selected);
  const MenuNode* codec = Find(*menu, "codec");
  ASSERT_NE(codec, nullptr);
  EXPECT_EQ(codec->label_key, "menu.codec");
  ASSERT_EQ(codec->children.size(), 3U);
  EXPECT_EQ(codec->children[1].id, "codec:hevc");
  EXPECT_EQ(codec->children[2].id, "codec:av1");
  EXPECT_TRUE(codec->children[2].selected);
  std::erase_if(tracks.quality, [](const QualityOption& option) {
    return option.codec != QualityCodec::kAv1 ||
           option.range != QualityRange::kSdr;
  });
  const auto single = BuildPlayerMenu(tracks, "");
  EXPECT_EQ(Find(*single, "picture"), nullptr);
  EXPECT_EQ(Find(*single, "codec"), nullptr);
  EXPECT_NE(Find(*single, "quality"), nullptr);
}

std::vector<std::string> Ids(const MenuNode& node) {
  std::vector<std::string> ids;
  ids.reserve(node.children.size());
  for (const MenuNode& child : node.children) {
    ids.push_back(child.id);
  }
  return ids;
}

std::vector<std::string> Groups(const MenuNode& node) {
  std::vector<std::string> groups;
  groups.reserve(node.children.size());
  for (const MenuNode& child : node.children) {
    groups.push_back(child.group);
  }
  return groups;
}

std::shared_ptr<const MenuNode> Themed(const TrackCatalogue& tracks,
                                       MenuDetail detail) {
  return BuildPlayerMenu(tracks, "", {}, false, true, false, detail);
}

TEST(PlayerMenuTest, AThemeWithoutDetailsOffersNoCodec) {
  const auto menu = Themed(Variants(), {});
  EXPECT_EQ(Find(*menu, "codec"), nullptr);
  const MenuNode* picture = Find(*menu, "picture");
  ASSERT_NE(picture, nullptr);
  EXPECT_EQ(picture->children.size(), 3U);
}

TEST(PlayerMenuTest, ADetailedThemeWithoutAPanelKeepsTheCodecPage) {
  const auto menu = Themed(Variants(), {.detailed = true});
  const MenuNode* codec = Find(*menu, "codec");
  ASSERT_NE(codec, nullptr);
  EXPECT_EQ(Groups(*codec), (std::vector<std::string>{"", "", ""}));
}

TEST(PlayerMenuTest, ADetailedPanelPutsTheCodecAtTheEndOfThePicturePage) {
  const auto menu = Themed(Variants(), {.detailed = true, .panel = true});
  EXPECT_EQ(Find(*menu, "codec"), nullptr);
  const MenuNode* picture = Find(*menu, "picture");
  ASSERT_NE(picture, nullptr);
  EXPECT_EQ(Ids(*picture), (std::vector<std::string>{
                               "picture:auto", "picture:hdr", "picture:sdr",
                               "codec:auto", "codec:av1", "codec:hevc"}));
  EXPECT_EQ(Groups(*picture),
            (std::vector<std::string>{"", "", "", "menu.codec", "menu.codec",
                                      "menu.codec"}));
  EXPECT_EQ(Find(*menu, "quality")->children.size(), 3U);
}

TEST(PlayerMenuTest, WithoutAPicturePageTheCodecEndsTheQualityPage) {
  TrackCatalogue tracks = Variants();
  std::erase_if(tracks.quality, [](const QualityOption& option) {
    return option.range != QualityRange::kSdr;
  });
  const auto menu = Themed(tracks, {.detailed = true, .panel = true});
  EXPECT_EQ(Find(*menu, "codec"), nullptr);
  const MenuNode* quality = Find(*menu, "quality");
  ASSERT_NE(quality, nullptr);
  ASSERT_EQ(quality->children.size(), 6U);
  EXPECT_EQ(quality->children[3].id, "codec:auto");
  EXPECT_EQ(quality->children[3].group, "menu.codec");
}

TEST(PlayerMenuTest, BarsRunFromTheLowestQualityAndCarryBothSegments) {
  const auto menu = Themed(
      Variants(), {.detailed = true, .panel = true, .quality_bars = true});
  const MenuNode* quality = Find(*menu, "quality");
  ASSERT_NE(quality, nullptr);
  ASSERT_EQ(quality->children.size(), 9U);
  EXPECT_EQ(Text(quality->children[0]), "720p");
  EXPECT_EQ(Text(quality->children[1]), "1080p");
  EXPECT_EQ(quality->children[2].id, "quality:auto");
  EXPECT_EQ(
      Groups(*quality),
      (std::vector<std::string>{"menu.quality", "menu.quality", "",
                                "menu.picture", "menu.picture", "menu.picture",
                                "menu.codec", "menu.codec", "menu.codec"}));
  EXPECT_EQ(Find(*menu, "codec"), nullptr);
  EXPECT_EQ(Find(*menu, "picture")->children.size(), 6U);
}

TEST(PlayerMenuTest, MarksTheResolutionThatHoldsThePinnedVariant) {
  const TrackCatalogue tracks = Variants();
  const auto menu = BuildPlayerMenu(
      tracks, VariantId(720, QualityCodec::kHevc, QualityRange::kPq));
  const MenuNode* quality = Find(*menu, "quality");
  ASSERT_NE(quality, nullptr);
  EXPECT_FALSE(quality->children[0].selected);
  EXPECT_FALSE(quality->children[1].selected);
  EXPECT_TRUE(quality->children[2].selected);
}

TEST(PlayerMenuTest, ParsesThePictureAndCodecChoices) {
  const PlayerMenuChoice range = ParsePlayerMenuChoice("picture:sdr");
  EXPECT_EQ(range.action, PlayerMenuAction::kSetVideoRange);
  EXPECT_EQ(range.range, RangePreference::kSdr);
  const PlayerMenuChoice codec = ParsePlayerMenuChoice("codec:av1");
  EXPECT_EQ(codec.action, PlayerMenuAction::kSetVideoCodec);
  EXPECT_EQ(codec.codec, QualityCodec::kAv1);
  EXPECT_EQ(ParsePlayerMenuChoice("codec:auto").codec, QualityCodec::kUnknown);
}

}
}
