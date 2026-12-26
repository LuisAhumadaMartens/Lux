# Content keys and `CMReadySampleBuffer` on Apple

Last verified: 2026-12-25

[ADR-0045](../adr/0045-render-apple-playback-from-sample-buffers-with-an-avplayer-capability-in-m7.md) defers a move
from `AVSampleBufferAttachContentKey` to the `CMReadySampleBuffer` content-key API until M9, when FairPlay lands. This
note assesses that move for the FairPlay path (#245, #367).

## Decision

Do not migrate. FairPlay attaches its key with `AVSampleBufferAttachContentKey` from Objective-C++ on every supported
release, with no second code path for the 27 releases.

- The SDK deprecates the function for Swift callers alone. The Apple port is Objective-C++ and gets no diagnostic.
- The same holds for enqueueing, so the path that the key belongs to is not moving under the port.
- `CMReadySampleBuffer` is a Swift generic structure with no C or Objective-C interface, so using it means adding Swift
  to Penumbra.
- It needs the 26 releases. The floors are iOS and tvOS 17 and macOS 14
  ([ADR-0039](../adr/0039-compatibility-matrix-and-support-tiers.md)), so the C function stays in the build either way.
- The measurements show no latency reason to move.

This replaces the premise in #245 that the port has to wrap both calls.

Reopen the question when any of these happens:

1. `AVSampleBufferAttachContentKey` or `enqueueSampleBuffer:` starts to warn in Objective-C++.
2. FairPlay playback on a device works through the Swift call and fails through the C function.
3. The Apple port moves to Swift for another reason, and the floors reach the 26 releases.

Check the first condition with each new Xcode, using the compile check under [Method](#method).

## Findings

The findings come from the Xcode 27.3 SDKs and from probes on macOS 27.2.

### Availability

| Call | Callable from | First release | Deprecated |
|------|---------------|---------------|------------|
| `AVSampleBufferAttachContentKey` | C, Objective-C, Swift | macOS 11.3; iOS and tvOS 14.5 | For Swift only, from 27.0 |
| `CMReadySampleBuffer.attach(contentKey:)` | Swift | macOS, iOS, and tvOS 26.0 | No |
| `enqueueSampleBuffer:` (`enqueue(_:)` in Swift) | Objective-C, Swift | macOS 10.13; iOS and tvOS 11.0 | For Swift only, from 27.0 |

Files that only make these calls compiled with `-Werror` and no diagnostic for iOS and tvOS with targets 17.0 and 27.0,
and for macOS with targets 14.0 and 27.0. In Swift, both older calls warn when the deployment target is 27.0, and not
when it is 17.0. `AVContentKeySession.h` puts the attach deprecation inside `#if defined(__swift__)`.

The replacement that Swift names for `enqueue(_:)` is a receiver on the render synchroniser. It is new in the 27
releases and takes a `CMReadySampleBuffer`. A port written in Swift would therefore meet both changes together.

### Key recipients

In these SDKs `AVURLAsset`, and so its subclass `AVFragmentedAsset`, adopts `AVContentKeyRecipient`. The sample-buffer
display layer and renderers do not, so a sample-buffer player cannot register them with the key session. It attaches the
key to each encrypted buffer before enqueueing it.

### What the Swift call does to the buffer

A `CMReadySampleBuffer` made with `init(unsafeBuffer:)` hands the wrapped `CMSampleBuffer` back from
`withUnsafeSampleBuffer`. After `attach(contentKey:)`, it hands back a different object that shares the data block. A
bridge that wraps the port's buffer, attaches the key and then enqueues the original would enqueue a buffer the call
replaced. It has to enqueue the buffer it reads back.

### Latency

The probe attached one ClearKey key to 20,000 one-sample video buffers, on an Apple M5 Max under heavy load.

| Call | Time per buffer |
|------|-----------------|
| C function from Objective-C++, six runs | 44 to 164 ns |
| C function from Swift, seven runs | 60 to 117 ns |
| Swift `attach(contentKey:)`, seven runs | 89 to 104 ns, with one run at 445 ns |

The Swift figure leaves out wrapping the buffer and reading it back. A stream with 60 video and 47 audio buffers a
second attaches 107 times a second, so even the slowest run costs under 50 µs a second.

### Error semantics

The C function reports failure through its return value and an `NSError`, and the Swift call throws. Neither is a
check that playback can decrypt. With a ClearKey key, the C function returned success for each of these:

- a clear video buffer, and the same buffer a second time;
- clear audio buffers of one and of eight packets;
- a buffer whose data was not ready, and a buffer with no samples;
- a buffer attached straight after `expire` on the key session.

The C function left nothing visible through the Core Media attachment functions, so a test cannot read an attachment
back to prove it.

## What this means for FairPlay

- Keep the attach call in the Objective-C++ side of the port, beside the code that builds the sample buffer.
- Read `AVContentKeyRequest.contentKey` when the session reports that the request succeeded. With ClearKey it was still
  `nil` straight after `processContentKeyResponse:`.
- Take decryption failures from the renderers, as the port already does for decode failures, not from the attach call.
- The spike in #245 still has to show that the renderers decrypt FairPlay `cbcs` audio and video.

## Plan if a condition is met

1. Enable Swift for the Apple build. CMake builds C, C++ and Objective-C++ today.
2. Add one bridge function that takes a sample buffer and a key, attaches, and returns the buffer to enqueue.
3. Call it on the 26 releases and later, and keep the C function below them.
4. Test the bridge with a ClearKey key, then run the FairPlay device cases through both calls.

The estimate is size S without the device runs. The main unknown is how Swift fits the static XCFramework
([Apple packaging](../architecture/apple-packaging.md)), which this note did not try.

## Method

The compile check, run for each SDK and deployment target:

```objc
#import <AVFoundation/AVFoundation.h>
void Feed(AVSampleBufferVideoRenderer* video, AVSampleBufferAudioRenderer* audio,
          CMSampleBufferRef buffer, AVContentKey* key) {
  NSError* error = nil;
  AVSampleBufferAttachContentKey(buffer, key, &error);
  [video enqueueSampleBuffer:buffer];
  [audio enqueueSampleBuffer:buffer];
}
```

```sh
xcrun --sdk iphoneos clang++ -std=c++2b -fobjc-arc -Werror -target arm64-apple-ios27.0 -c check.mm
```

The runtime probes made a real `AVContentKey` without FairPlay credentials: an `AVContentKeySession` for
`AVContentKeySystemClearKey`, `processContentKeyRequestWithIdentifier:initializationData:options:` with an identifier,
and `contentKeyResponseWithClearKeyData:initializationVector:` as the response. The buffers held clear placeholder
bytes.

Not covered: FairPlay, decryption by a renderer, encrypted buffers, and runs on iOS or tvOS devices or simulators.
