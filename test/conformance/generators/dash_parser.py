import argparse
from pathlib import Path
import xml.etree.ElementTree as ET


FIXTURES = Path(__file__).resolve().parents[2] / "umbra/manifest/fixtures/published"


def presentation(kind, **attributes):
    return ET.Element("MPD", {
        "xmlns": "urn:mpeg:dash:schema:mpd:2011",
        "profiles": "urn:mpeg:dash:profile:isoff-live:2011",
        "type": kind,
        "minBufferTime": "PT2S",
        **attributes,
    })


def live(publish_time):
    return presentation(
        "dynamic", availabilityStartTime="1970-01-01T00:00:00Z",
        publishTime=publish_time, minimumUpdatePeriod="PT2S",
        timeShiftBufferDepth="PT1M", maxSegmentDuration="PT2.006S",
    )


def utc_timing(mpd):
    ET.SubElement(mpd, "UTCTiming", schemeIdUri="urn:mpeg:dash:utc:http-xsdate:2014",
                  value="https://clock.example/utc?format=iso&precision=ms")


def tracks(period, audio_template, video_template, *, explicit_ids):
    audio_attributes = {"id": "10"} if explicit_ids else {}
    audio = ET.SubElement(period, "AdaptationSet", **audio_attributes, lang="es",
                          contentType="audio", mimeType="audio/mp4", segmentAlignment="true")
    ET.SubElement(audio, "Role", schemeIdUri="urn:mpeg:dash:role:2011", value="main")
    audio.append(audio_template)
    representation = ET.SubElement(audio, "Representation", id="tone", bandwidth="64000",
                                   audioSamplingRate="48000", codecs="mp4a.40.2")
    ET.SubElement(representation, "AudioChannelConfiguration", value="2",
                  schemeIdUri="urn:mpeg:dash:23003:3:audio_channel_configuration:2011")

    video_attributes = {"id": "20"} if explicit_ids else {}
    video = ET.SubElement(period, "AdaptationSet", **video_attributes, contentType="video",
                          mimeType="video/mp4", segmentAlignment="true")
    ET.SubElement(video, "Role", schemeIdUri="urn:mpeg:dash:role:2011", value="main")
    video.append(video_template)
    ET.SubElement(video, "Representation", id="pattern", bandwidth="240000",
                  width="480", height="270", frameRate="50/2", sar="1:1", codecs="avc1.64001e")


def template(address, **attributes):
    return ET.Element("SegmentTemplate", initialization="$RepresentationID$/header.mp4",
                      media=f"$RepresentationID$/chunk-{address}.m4s", **attributes)


def number_vod():
    mpd = presentation("static", mediaPresentationDuration="PT1H", maxSegmentDuration="PT2S")
    period = ET.SubElement(mpd, "Period", id="pattern-hour", start="PT0S")
    tracks(period, template("$Number$", duration="2", startNumber="1"),
           template("$Number$", duration="2", startNumber="1"), explicit_ids=False)
    return mpd


def timeline_live():
    mpd = live("2025-06-15T15:07:50Z")
    period = ET.SubElement(mpd, "Period", id="rolling-window", start="PT0S")
    audio = template("$Time$", timescale="48000")
    audio_timeline = ET.SubElement(audio, "SegmentTimeline")
    ET.SubElement(audio_timeline, "S", t="83999999999488", d="95232")
    for _ in range(7):
        ET.SubElement(audio_timeline, "S", d="96256", r="2")
        ET.SubElement(audio_timeline, "S", d="95232")
    ET.SubElement(audio_timeline, "S", d="96256", r="1")
    video = template("$Time$", timescale="90000")
    video_timeline = ET.SubElement(video, "SegmentTimeline")
    ET.SubElement(video_timeline, "S", t="157500000000000", d="180000", r="30")
    tracks(period, audio, video, explicit_ids=True)
    utc_timing(mpd)
    return mpd


def multi_period_live():
    mpd = live("2025-06-15T15:07:40Z")
    for name, start in (("previous", 1_750_000_000), ("current", 1_750_000_060)):
        period = ET.SubElement(mpd, "Period", id=name, start=f"PT{start}S")
        addressing = {"duration": "2", "startNumber": str(start // 2),
                      "presentationTimeOffset": str(start)}
        tracks(period, template("$Number$", **addressing), template("$Number$", **addressing),
               explicit_ids=True)
    utc_timing(mpd)
    return mpd


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args()
    fixtures = {
        "lux-dash-number-vod": number_vod(),
        "lux-dash-timeline-live": timeline_live(),
        "lux-dash-multi-period-live": multi_period_live(),
    }
    for name, mpd in fixtures.items():
        ET.indent(mpd)
        expected = ET.tostring(mpd, encoding="utf-8", xml_declaration=True) + b"\n"
        path = FIXTURES / f"{name}.mpd"
        if args.check:
            if not path.is_file() or path.read_bytes() != expected:
                parser.error(f"{path.name} differs from the generated fixture")
        else:
            path.write_bytes(expected)


if __name__ == "__main__":
    main()
