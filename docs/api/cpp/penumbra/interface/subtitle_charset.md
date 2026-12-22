\file penumbra/interface/subtitle_charset.h
Platform capability for converting legacy multibyte subtitle bytes to UTF-8. A port offers it through `Port::GetSubtitleCharsetConverter`, and the [port contract](https://github.com/LuisAhumadaMartens/lux/blob/main/docs/architecture/port-contract.md#subtitle-character-conversion) states the rules.

\enum penumbra::SubtitleCharset
Multibyte encodings a converter decodes. Umbra decodes UTF-8, UTF-16 and the single-byte encodings itself.

\var penumbra::SubtitleCharset::kShiftJis
Shift_JIS as Windows code page 932, the superset that Japanese subtitle files use.

\var penumbra::SubtitleCharset::kGb18030
GB18030, which also covers GBK and GB2312 text.

\class penumbra::SubtitleCharsetConverter
Strict conversion of subtitle bytes to UTF-8 with the platform's own tables. An implementation keeps no state between calls, retains no input and may be called from any thread.

\fn virtual std::optional<std::string> penumbra::SubtitleCharsetConverter::Decode(SubtitleCharset charset, std::string_view bytes) const
Decodes all of `bytes` from `charset` and returns the text as UTF-8, or an empty string for empty input. Returns `std::nullopt` when any byte sequence is malformed, truncated or unassigned, or when the platform has no converter for `charset`; it never substitutes a replacement character.
