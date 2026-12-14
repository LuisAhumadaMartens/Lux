#include "penumbra/apple/media_player_now_playing_backend.h"

#import <Foundation/Foundation.h>
#import <MediaPlayer/MediaPlayer.h>

#include "gtest/gtest.h"

namespace penumbra::apple {
namespace {

NowPlayingInfo Sample() {
  NowPlayingInfo info;
  info.metadata.title = "Title";
  info.metadata.artist = "Artist";
  info.metadata.album = "Album";
  info.elapsed_seconds = 12.5;
  info.duration_seconds = 300.0;
  info.has_duration = true;
  info.playback_rate = 1.0;
  return info;
}

NSDictionary* Current() { return MPNowPlayingInfoCenter.defaultCenter.nowPlayingInfo; }

TEST(MediaPlayerNowPlayingBackendTest, PublishWritesTheInfoDictionary) {
  MediaPlayerNowPlayingBackend backend;
  backend.Publish(Sample());
  NSDictionary* const info = Current();
  ASSERT_NE(info, nil);
  EXPECT_TRUE([info[MPMediaItemPropertyTitle] isEqualToString:@"Title"]);
  EXPECT_TRUE([info[MPMediaItemPropertyArtist] isEqualToString:@"Artist"]);
  EXPECT_TRUE([info[MPMediaItemPropertyAlbumTitle] isEqualToString:@"Album"]);
  EXPECT_DOUBLE_EQ([info[MPNowPlayingInfoPropertyElapsedPlaybackTime] doubleValue], 12.5);
  EXPECT_DOUBLE_EQ([info[MPMediaItemPropertyPlaybackDuration] doubleValue], 300.0);
  EXPECT_DOUBLE_EQ([info[MPNowPlayingInfoPropertyPlaybackRate] doubleValue], 1.0);
  EXPECT_FALSE([info[MPNowPlayingInfoPropertyIsLiveStream] boolValue]);
}

TEST(MediaPlayerNowPlayingBackendTest, LiveStreamOmitsTheDurationAndSetsTheFlag) {
  MediaPlayerNowPlayingBackend backend;
  NowPlayingInfo info = Sample();
  info.has_duration = false;
  info.live = true;
  backend.Publish(info);
  NSDictionary* const published = Current();
  EXPECT_EQ(published[MPMediaItemPropertyPlaybackDuration], nil);
  EXPECT_TRUE([published[MPNowPlayingInfoPropertyIsLiveStream] boolValue]);
}

TEST(MediaPlayerNowPlayingBackendTest, EmptyTextFieldsAreOmitted) {
  MediaPlayerNowPlayingBackend backend;
  NowPlayingInfo info = Sample();
  info.metadata = NowPlayingMetadata();
  backend.Publish(info);
  NSDictionary* const published = Current();
  EXPECT_EQ(published[MPMediaItemPropertyTitle], nil);
  EXPECT_EQ(published[MPMediaItemPropertyArtist], nil);
  EXPECT_EQ(published[MPMediaItemPropertyAlbumTitle], nil);
}

TEST(MediaPlayerNowPlayingBackendTest, ClearRemovesTheInfo) {
  MediaPlayerNowPlayingBackend backend;
  backend.Publish(Sample());
  backend.Clear();
  EXPECT_EQ(Current(), nil);
}

TEST(MediaPlayerNowPlayingBackendTest, DestructionRemovesTheInfo) {
  {
    MediaPlayerNowPlayingBackend backend;
    backend.Publish(Sample());
  }
  EXPECT_EQ(Current(), nil);
}

TEST(MediaPlayerNowPlayingBackendTest, AvailabilityTogglesTheRemoteCommands) {
  MediaPlayerNowPlayingBackend backend;
  RemoteCommandAvailability availability;
  availability.play = true;
  availability.skip_forward = true;
  availability.change_position = true;
  availability.skip_interval_seconds = 15.0;
  backend.SetCommandAvailability(availability);
  MPRemoteCommandCenter* const center = MPRemoteCommandCenter.sharedCommandCenter;
  EXPECT_TRUE(center.playCommand.enabled);
  EXPECT_FALSE(center.pauseCommand.enabled);
  EXPECT_FALSE(center.togglePlayPauseCommand.enabled);
  EXPECT_TRUE(center.skipForwardCommand.enabled);
  EXPECT_FALSE(center.skipBackwardCommand.enabled);
  EXPECT_TRUE(center.changePlaybackPositionCommand.enabled);
  EXPECT_DOUBLE_EQ([center.skipForwardCommand.preferredIntervals.firstObject doubleValue], 15.0);
  backend.SetCommandAvailability(RemoteCommandAvailability());
  EXPECT_FALSE(center.playCommand.enabled);
  EXPECT_FALSE(center.skipForwardCommand.enabled);
}

TEST(MediaPlayerNowPlayingBackendTest, DestructionDisablesEveryCommand) {
  {
    MediaPlayerNowPlayingBackend backend;
    RemoteCommandAvailability availability;
    availability.play = true;
    availability.pause = true;
    backend.SetCommandAvailability(availability);
  }
  MPRemoteCommandCenter* const center = MPRemoteCommandCenter.sharedCommandCenter;
  EXPECT_FALSE(center.playCommand.enabled);
  EXPECT_FALSE(center.pauseCommand.enabled);
}

TEST(MediaPlayerNowPlayingBackendTest, SinkCanBeSetAndDetached) {
  MediaPlayerNowPlayingBackend backend;
  backend.SetCommandSink(nullptr);
  backend.Publish(Sample());
  EXPECT_NE(Current(), nil);
}

}  // namespace
}  // namespace penumbra::apple
