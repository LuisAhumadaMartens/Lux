export type UiStringKey =
  | "ad.countdown"
  | "ad.countdown_compact"
  | "ad.pod_position"
  | "ad.pod_position_compact"
  | "announce.ad_started"
  | "announce.behind_live_edge"
  | "announce.error"
  | "announce.live_edge"
  | "announce.pause"
  | "announce.play"
  | "announce.seeked"
  | "control.ad_learn_more"
  | "control.fullscreen"
  | "control.go_live"
  | "control.live"
  | "control.mute"
  | "control.pause"
  | "control.pip"
  | "control.play"
  | "control.replay"
  | "control.seek"
  | "control.settings"
  | "control.skip_ad"
  | "control.volume"
  | "error.code_1001.advice"
  | "error.code_1001.title"
  | "error.code_1002.advice"
  | "error.code_1002.title"
  | "error.code_1006.advice"
  | "error.code_1006.title"
  | "error.code_1010.advice"
  | "error.code_1010.title"
  | "error.code_3001.advice"
  | "error.code_3001.title"
  | "error.code_4001.advice"
  | "error.code_4001.title"
  | "error.code_5001.advice"
  | "error.code_5001.title"
  | "error.copied"
  | "error.copy_code"
  | "error.generic.advice"
  | "error.generic.title"
  | "error.leave_fullscreen"
  | "error.message"
  | "error.retry"
  | "error.title"
  | "menu.audio"
  | "menu.captions"
  | "menu.captions.off"
  | "menu.close"
  | "menu.literal"
  | "menu.quality"
  | "menu.quality.auto"
  | "menu.speed"
  | "menu.speed.normal"
  | "menu.subtitles"
  | "statistics.audio"
  | "statistics.bitrate"
  | "statistics.buffer"
  | "statistics.close"
  | "statistics.code"
  | "statistics.codec"
  | "statistics.copied"
  | "statistics.copy"
  | "statistics.decoder"
  | "statistics.dropped"
  | "statistics.dropped_frames"
  | "statistics.hardware"
  | "statistics.last_code"
  | "statistics.live_delay"
  | "statistics.network"
  | "statistics.now"
  | "statistics.progress"
  | "statistics.quality"
  | "statistics.quality_auto"
  | "statistics.quality_auto_device"
  | "statistics.quality_auto_setting"
  | "statistics.quality_auto_size"
  | "statistics.quality_changes"
  | "statistics.quality_chosen"
  | "statistics.software"
  | "statistics.stall"
  | "statistics.stalls"
  | "statistics.swipe"
  | "statistics.time_to_start"
  | "statistics.value_ahead"
  | "statistics.value_average"
  | "statistics.value_dropped"
  | "statistics.video"
  | "time.behind_live"
  | "value.live"
  | "value.muted"
  | "value.percent"
  | "value.time_of_total"

export const uiStrings = {
  "ad.countdown": {
    "ar-XB": "[{seconds, plural, one {Skip in # second} other {Skip in # seconds}}]",
    "en": "{seconds, plural, one {Skip in # second} other {Skip in # seconds}}",
    "en-XA": "[{seconds, plural, one {Skíp íñ # séçóñd} other {Skíp íñ # séçóñds}} ~~~]",
    "ru": "{seconds, plural, one {Пропустить через # секунду} few {Пропустить через # секунды} many {Пропустить через # секунд} other {Пропустить через # секунды}}"
  },
  "ad.countdown_compact": {
    "ar-XB": "[Skip in {seconds}]",
    "en": "Skip in {seconds}",
    "en-XA": "[Skíp íñ {seconds} ~~~]",
    "ru": "Пропустить через {seconds} с"
  },
  "ad.pod_position": {
    "ar-XB": "[Ad {index} of {count}]",
    "en": "Ad {index} of {count}",
    "en-XA": "[Ád {index} óf {count} ~~~]",
    "ru": "Реклама {index} из {count}"
  },
  "ad.pod_position_compact": {
    "ar-XB": "[Ad {index}/{count}]",
    "en": "Ad {index}/{count}",
    "en-XA": "[Ád {index}/{count} ~~~]",
    "ru": "Реклама {index}/{count}"
  },
  "announce.ad_started": {
    "ar-XB": "[Advertisement]",
    "en": "Advertisement",
    "en-XA": "[Ádvértíséméñt ~~~]",
    "ru": "Реклама"
  },
  "announce.behind_live_edge": {
    "ar-XB": "[Behind live]",
    "en": "Behind live",
    "en-XA": "[Béhíñd lívé ~~~]",
    "ru": "Отставание от прямого эфира"
  },
  "announce.error": {
    "ar-XB": "[Playback error {code}]",
    "en": "Playback error {code}",
    "en-XA": "[Pláýbáçk érrór {code} ~~~]",
    "ru": "Ошибка воспроизведения {code}"
  },
  "announce.live_edge": {
    "ar-XB": "[Live]",
    "en": "Live",
    "en-XA": "[Lívé ~~~]",
    "ru": "В прямом эфире"
  },
  "announce.pause": {
    "ar-XB": "[Paused]",
    "en": "Paused",
    "en-XA": "[Páúséd ~~~]",
    "ru": "Пауза"
  },
  "announce.play": {
    "ar-XB": "[Playing]",
    "en": "Playing",
    "en-XA": "[Pláýíñg ~~~]",
    "ru": "Воспроизведение"
  },
  "announce.seeked": {
    "ar-XB": "[Playback position changed to {position_s, plural, one {# second} other {# seconds}}]",
    "en": "Playback position changed to {position_s, plural, one {# second} other {# seconds}}",
    "en-XA": "[Pláýbáçk pósítíóñ çháñgéd tó {position_s, plural, one {# séçóñd} other {# séçóñds}} ~~~]",
    "ru": "Позиция воспроизведения изменена на {position_s, plural, one {# секунду} few {# секунды} many {# секунд} other {# секунды}}"
  },
  "control.ad_learn_more": {
    "ar-XB": "[Learn more]",
    "en": "Learn more",
    "en-XA": "[Léárñ móré ~~~]",
    "ru": "Подробнее"
  },
  "control.fullscreen": {
    "ar-XB": "[Full screen]",
    "en": "Full screen",
    "en-XA": "[Fúll sçrééñ ~~~]",
    "ru": "На весь экран"
  },
  "control.go_live": {
    "ar-XB": "[Go to live]",
    "en": "Go to live",
    "en-XA": "[Gó tó lívé ~~~]",
    "ru": "Перейти в эфир"
  },
  "control.live": {
    "ar-XB": "[LIVE]",
    "en": "LIVE",
    "en-XA": "[LÍVÉ ~~~]",
    "ru": "В ЭФИРЕ"
  },
  "control.mute": {
    "ar-XB": "[Mute]",
    "en": "Mute",
    "en-XA": "[Múté ~~~]",
    "ru": "Выключить звук"
  },
  "control.pause": {
    "ar-XB": "[Pause]",
    "en": "Pause",
    "en-XA": "[Páúsé ~~~]",
    "ru": "Пауза"
  },
  "control.pip": {
    "ar-XB": "[Picture in picture]",
    "en": "Picture in picture",
    "en-XA": "[Píçtúré íñ píçtúré ~~~]",
    "ru": "Картинка в картинке"
  },
  "control.play": {
    "ar-XB": "[Play]",
    "en": "Play",
    "en-XA": "[Pláý ~~~]",
    "ru": "Воспроизвести"
  },
  "control.replay": {
    "ar-XB": "[Replay]",
    "en": "Replay",
    "en-XA": "[Répláý ~~~]",
    "ru": "Воспроизвести снова"
  },
  "control.seek": {
    "ar-XB": "[Seek]",
    "en": "Seek",
    "en-XA": "[Séék ~~~]",
    "ru": "Перемотка"
  },
  "control.settings": {
    "ar-XB": "[Settings]",
    "en": "Settings",
    "en-XA": "[Séttíñgs ~~~]",
    "ru": "Настройки"
  },
  "control.skip_ad": {
    "ar-XB": "[Skip ad]",
    "en": "Skip ad",
    "en-XA": "[Skíp ád ~~~]",
    "ru": "Пропустить рекламу"
  },
  "control.volume": {
    "ar-XB": "[Volume]",
    "en": "Volume",
    "en-XA": "[Vólúmé ~~~]",
    "ru": "Громкость"
  },
  "error.code_1001.advice": {
    "ar-XB": "[Check your connection, then try again.]",
    "en": "Check your connection, then try again.",
    "en-XA": "[Çhéçk ýóúr çóññéçtíóñ, théñ trý ágáíñ. ~~~]",
    "ru": "Проверьте подключение и попробуйте ещё раз."
  },
  "error.code_1001.title": {
    "ar-XB": "[Can’t connect]",
    "en": "Can’t connect",
    "en-XA": "[Çáñ’t çóññéçt ~~~]",
    "ru": "Не удалось подключиться"
  },
  "error.code_1002.advice": {
    "ar-XB": "[Your account or region may not include it.]",
    "en": "Your account or region may not include it.",
    "en-XA": "[Yóúr áççóúñt ór régíóñ máý ñót íñçlúdé ít. ~~~]",
    "ru": "Возможно, оно недоступно для вашей учётной записи или в вашем регионе."
  },
  "error.code_1002.title": {
    "ar-XB": "[You can’t watch this video]",
    "en": "You can’t watch this video",
    "en-XA": "[Yóú çáñ’t wátçh thís vídéó ~~~]",
    "ru": "Вы не можете посмотреть это видео"
  },
  "error.code_1006.advice": {
    "ar-XB": "[It may have been moved or removed.]",
    "en": "It may have been moved or removed.",
    "en-XA": "[Ít máý hávé bééñ móvéd ór rémóvéd. ~~~]",
    "ru": "Возможно, его переместили или удалили."
  },
  "error.code_1006.title": {
    "ar-XB": "[This video isn’t available]",
    "en": "This video isn’t available",
    "en-XA": "[Thís vídéó ísñ’t áváíláblé ~~~]",
    "ru": "Видео недоступно"
  },
  "error.code_1010.advice": {
    "ar-XB": "[Try again in a moment.]",
    "en": "Try again in a moment.",
    "en-XA": "[Trý ágáíñ íñ á móméñt. ~~~]",
    "ru": "Попробуйте ещё раз через минуту."
  },
  "error.code_1010.title": {
    "ar-XB": "[The service is busy]",
    "en": "The service is busy",
    "en-XA": "[Thé sérvíçé ís búsý ~~~]",
    "ru": "Сервис занят"
  },
  "error.code_3001.advice": {
    "ar-XB": "[The file can’t be read.]",
    "en": "The file can’t be read.",
    "en-XA": "[Thé fílé çáñ’t bé réád. ~~~]",
    "ru": "Не удалось прочитать файл."
  },
  "error.code_3001.title": {
    "ar-XB": "[This video is damaged]",
    "en": "This video is damaged",
    "en-XA": "[Thís vídéó ís dámágéd ~~~]",
    "ru": "Видео повреждено"
  },
  "error.code_4001.advice": {
    "ar-XB": "[Try another browser or device.]",
    "en": "Try another browser or device.",
    "en-XA": "[Trý áñóthér brówsér ór dévíçé. ~~~]",
    "ru": "Попробуйте другой браузер или устройство."
  },
  "error.code_4001.title": {
    "ar-XB": "[This device can’t play this video]",
    "en": "This device can’t play this video",
    "en-XA": "[Thís dévíçé çáñ’t pláý thís vídéó ~~~]",
    "ru": "Устройство не может воспроизвести это видео"
  },
  "error.code_5001.advice": {
    "ar-XB": "[It can’t be unlocked on this device or account.]",
    "en": "It can’t be unlocked on this device or account.",
    "en-XA": "[Ít çáñ’t bé úñlóçkéd óñ thís dévíçé ór áççóúñt. ~~~]",
    "ru": "Его нельзя разблокировать на этом устройстве или с этой учётной записью."
  },
  "error.code_5001.title": {
    "ar-XB": "[This video is protected]",
    "en": "This video is protected",
    "en-XA": "[Thís vídéó ís prótéçtéd ~~~]",
    "ru": "Видео защищено"
  },
  "error.copied": {
    "ar-XB": "[Copied]",
    "en": "Copied",
    "en-XA": "[Çópíéd ~~~]",
    "ru": "Скопировано"
  },
  "error.copy_code": {
    "ar-XB": "[{code}, copy]",
    "en": "{code}, copy",
    "en-XA": "[{code}, çópý ~~~]",
    "ru": "{code}, скопировать"
  },
  "error.generic.advice": {
    "ar-XB": "[Close the video and open it again.]",
    "en": "Close the video and open it again.",
    "en-XA": "[Çlósé thé vídéó áñd ópéñ ít ágáíñ. ~~~]",
    "ru": "Закройте видео и откройте его снова."
  },
  "error.generic.title": {
    "ar-XB": "[Something went wrong]",
    "en": "Something went wrong",
    "en-XA": "[Sóméthíñg wéñt wróñg ~~~]",
    "ru": "Что-то пошло не так"
  },
  "error.leave_fullscreen": {
    "ar-XB": "[Leave full screen]",
    "en": "Leave full screen",
    "en-XA": "[Léávé fúll sçrééñ ~~~]",
    "ru": "Выйти из полноэкранного режима"
  },
  "error.message": {
    "ar-XB": "[{category, select, network {Network error {code}.} decode {Decoder error {code}.} other {Playback stopped. Error {code}.}}]",
    "en": "{category, select, network {Network error {code}.} decode {Decoder error {code}.} other {Playback stopped. Error {code}.}}",
    "en-XA": "[{category, select, network {Ñétwórk érrór {code}.} decode {Déçódér érrór {code}.} other {Pláýbáçk stóppéd. Érrór {code}.}} ~~~]",
    "ru": "{category, select, network {Ошибка сети {code}.} decode {Ошибка декодирования {code}.} other {Воспроизведение остановлено. Ошибка {code}.}}"
  },
  "error.retry": {
    "ar-XB": "[Try again]",
    "en": "Try again",
    "en-XA": "[Trý ágáíñ ~~~]",
    "ru": "Попробовать ещё раз"
  },
  "error.title": {
    "ar-XB": "[Playback error]",
    "en": "Playback error",
    "en-XA": "[Pláýbáçk érrór ~~~]",
    "ru": "Ошибка воспроизведения"
  },
  "menu.audio": {
    "ar-XB": "[Audio]",
    "en": "Audio",
    "en-XA": "[Áúdíó ~~~]",
    "ru": "Звук"
  },
  "menu.captions": {
    "ar-XB": "[Captions]",
    "en": "Captions",
    "en-XA": "[Çáptíóñs ~~~]",
    "ru": "Субтитры"
  },
  "menu.captions.off": {
    "ar-XB": "[Off]",
    "en": "Off",
    "en-XA": "[Óff ~~~]",
    "ru": "Выкл."
  },
  "menu.close": {
    "ar-XB": "[Close]",
    "en": "Close",
    "en-XA": "[Çlósé ~~~]",
    "ru": "Закрыть"
  },
  "menu.literal": {
    "ar-XB": "[{text}]",
    "en": "{text}",
    "en-XA": "[{text} ~~~]",
    "ru": "{text}"
  },
  "menu.quality": {
    "ar-XB": "[Quality]",
    "en": "Quality",
    "en-XA": "[Qúálítý ~~~]",
    "ru": "Качество"
  },
  "menu.quality.auto": {
    "ar-XB": "[Auto]",
    "en": "Auto",
    "en-XA": "[Áútó ~~~]",
    "ru": "Авто"
  },
  "menu.speed": {
    "ar-XB": "[Speed]",
    "en": "Speed",
    "en-XA": "[Spééd ~~~]",
    "ru": "Скорость"
  },
  "menu.speed.normal": {
    "ar-XB": "[Normal]",
    "en": "Normal",
    "en-XA": "[Ñórmál ~~~]",
    "ru": "Обычная"
  },
  "menu.subtitles": {
    "ar-XB": "[Subtitles]",
    "en": "Subtitles",
    "en-XA": "[Súbtítlés ~~~]",
    "ru": "Субтитры"
  },
  "statistics.audio": {
    "ar-XB": "[Audio]",
    "en": "Audio",
    "en-XA": "[Áúdíó ~~~]",
    "ru": "Аудио"
  },
  "statistics.bitrate": {
    "ar-XB": "[Bit rate]",
    "en": "Bit rate",
    "en-XA": "[Bít ráté ~~~]",
    "ru": "Битрейт"
  },
  "statistics.buffer": {
    "ar-XB": "[Buffer]",
    "en": "Buffer",
    "en-XA": "[Búffér ~~~]",
    "ru": "Буфер"
  },
  "statistics.close": {
    "ar-XB": "[Close statistics]",
    "en": "Close statistics",
    "en-XA": "[Çlósé státístíçs ~~~]",
    "ru": "Закрыть статистику"
  },
  "statistics.code": {
    "ar-XB": "[Statistics code]",
    "en": "Statistics code",
    "en-XA": "[Státístíçs çódé ~~~]",
    "ru": "Код статистики"
  },
  "statistics.codec": {
    "ar-XB": "[Codec]",
    "en": "Codec",
    "en-XA": "[Çódéç ~~~]",
    "ru": "Кодек"
  },
  "statistics.copied": {
    "ar-XB": "[Copied]",
    "en": "Copied",
    "en-XA": "[Çópíéd ~~~]",
    "ru": "Скопировано"
  },
  "statistics.copy": {
    "ar-XB": "[Copy all]",
    "en": "Copy all",
    "en-XA": "[Çópý áll ~~~]",
    "ru": "Скопировать всё"
  },
  "statistics.decoder": {
    "ar-XB": "[Decoder]",
    "en": "Decoder",
    "en-XA": "[Déçódér ~~~]",
    "ru": "Декодер"
  },
  "statistics.dropped": {
    "ar-XB": "[Dropped]",
    "en": "Dropped",
    "en-XA": "[Dróppéd ~~~]",
    "ru": "Пропущено"
  },
  "statistics.dropped_frames": {
    "ar-XB": "[Dropped frames]",
    "en": "Dropped frames",
    "en-XA": "[Dróppéd frámés ~~~]",
    "ru": "Пропущенные кадры"
  },
  "statistics.hardware": {
    "ar-XB": "[Hardware]",
    "en": "Hardware",
    "en-XA": "[Hárdwáré ~~~]",
    "ru": "Аппаратный"
  },
  "statistics.last_code": {
    "ar-XB": "[Last code]",
    "en": "Last code",
    "en-XA": "[Lást çódé ~~~]",
    "ru": "Последний код"
  },
  "statistics.live_delay": {
    "ar-XB": "[Live delay]",
    "en": "Live delay",
    "en-XA": "[Lívé déláý ~~~]",
    "ru": "Задержка эфира"
  },
  "statistics.network": {
    "ar-XB": "[Network]",
    "en": "Network",
    "en-XA": "[Ñétwórk ~~~]",
    "ru": "Сеть"
  },
  "statistics.now": {
    "ar-XB": "[now]",
    "en": "now",
    "en-XA": "[ñów ~~~]",
    "ru": "сейчас"
  },
  "statistics.progress": {
    "ar-XB": "[{entered} of {total}]",
    "en": "{entered} of {total}",
    "en-XA": "[{entered} óf {total} ~~~]",
    "ru": "{entered} из {total}"
  },
  "statistics.quality": {
    "ar-XB": "[Quality]",
    "en": "Quality",
    "en-XA": "[Qúálítý ~~~]",
    "ru": "Качество"
  },
  "statistics.quality_auto": {
    "ar-XB": "[Auto, highest available]",
    "en": "Auto, highest available",
    "en-XA": "[Áútó, híghést áváíláblé ~~~]",
    "ru": "Авто, наивысшее"
  },
  "statistics.quality_auto_device": {
    "ar-XB": "[Auto, limited by the device]",
    "en": "Auto, limited by the device",
    "en-XA": "[Áútó, límítéd bý thé dévíçé ~~~]",
    "ru": "Авто, по устройству"
  },
  "statistics.quality_auto_setting": {
    "ar-XB": "[Auto, limited by a setting]",
    "en": "Auto, limited by a setting",
    "en-XA": "[Áútó, límítéd bý á séttíñg ~~~]",
    "ru": "Авто, по настройке"
  },
  "statistics.quality_auto_size": {
    "ar-XB": "[Auto, limited by player size]",
    "en": "Auto, limited by player size",
    "en-XA": "[Áútó, límítéd bý pláýér sízé ~~~]",
    "ru": "Авто, по размеру плеера"
  },
  "statistics.quality_changes": {
    "ar-XB": "[Quality changes]",
    "en": "Quality changes",
    "en-XA": "[Qúálítý çháñgés ~~~]",
    "ru": "Смены качества"
  },
  "statistics.quality_chosen": {
    "ar-XB": "[Chosen by the viewer]",
    "en": "Chosen by the viewer",
    "en-XA": "[Çhóséñ bý thé víéwér ~~~]",
    "ru": "Выбрано зрителем"
  },
  "statistics.software": {
    "ar-XB": "[Software]",
    "en": "Software",
    "en-XA": "[Sóftwáré ~~~]",
    "ru": "Программный"
  },
  "statistics.stall": {
    "ar-XB": "[Stall]",
    "en": "Stall",
    "en-XA": "[Stáll ~~~]",
    "ru": "Остановка"
  },
  "statistics.stalls": {
    "ar-XB": "[Stalls]",
    "en": "Stalls",
    "en-XA": "[Stálls ~~~]",
    "ru": "Остановки"
  },
  "statistics.swipe": {
    "ar-XB": "[Swipe]",
    "en": "Swipe",
    "en-XA": "[Swípé ~~~]",
    "ru": "Смахните"
  },
  "statistics.time_to_start": {
    "ar-XB": "[Time to start]",
    "en": "Time to start",
    "en-XA": "[Tímé tó stárt ~~~]",
    "ru": "До запуска"
  },
  "statistics.value_ahead": {
    "ar-XB": "[{value} s ahead]",
    "en": "{value} s ahead",
    "en-XA": "[{value} s áhéád ~~~]",
    "ru": "{value} с впереди"
  },
  "statistics.value_average": {
    "ar-XB": "[{value} Mbit/s average]",
    "en": "{value} Mbit/s average",
    "en-XA": "[{value} Mbít/s ávérágé ~~~]",
    "ru": "{value} Mbit/s в среднем"
  },
  "statistics.value_dropped": {
    "ar-XB": "[{dropped} of {frames} frames]",
    "en": "{dropped} of {frames} frames",
    "en-XA": "[{dropped} óf {frames} frámés ~~~]",
    "ru": "{dropped} из {frames} кадров"
  },
  "statistics.video": {
    "ar-XB": "[Video]",
    "en": "Video",
    "en-XA": "[Vídéó ~~~]",
    "ru": "Видео"
  },
  "time.behind_live": {
    "ar-XB": "[-{clock}]",
    "en": "-{clock}",
    "en-XA": "[-{clock} ~~~]",
    "ru": "-{clock}"
  },
  "value.live": {
    "ar-XB": "[Live, {behind_s, plural, one {# second} other {# seconds}} behind]",
    "en": "Live, {behind_s, plural, one {# second} other {# seconds}} behind",
    "en-XA": "[Lívé, {behind_s, plural, one {# séçóñd} other {# séçóñds}} béhíñd ~~~]",
    "ru": "Прямой эфир, отставание на {behind_s, plural, one {# секунду} few {# секунды} many {# секунд} other {# секунды}}"
  },
  "value.muted": {
    "ar-XB": "[Muted]",
    "en": "Muted",
    "en-XA": "[Mútéd ~~~]",
    "ru": "Без звука"
  },
  "value.percent": {
    "ar-XB": "[{percent}%]",
    "en": "{percent}%",
    "en-XA": "[{percent}% ~~~]",
    "ru": "{percent}%"
  },
  "value.time_of_total": {
    "ar-XB": "[{elapsed_s, plural, one {# second} other {# seconds}} of {total_s, plural, one {# second} other {# seconds}}]",
    "en": "{elapsed_s, plural, one {# second} other {# seconds}} of {total_s, plural, one {# second} other {# seconds}}",
    "en-XA": "[{elapsed_s, plural, one {# séçóñd} other {# séçóñds}} óf {total_s, plural, one {# séçóñd} other {# séçóñds}} ~~~]",
    "ru": "{elapsed_s, plural, one {# секунда} few {# секунды} many {# секунд} other {# секунды}} из {total_s, plural, one {# секунды} few {# секунд} many {# секунд} other {# секунд}}"
  }
} as const

export const uiLocaleDirections = {
  "ar-XB": "rtl",
  "en": "ltr",
  "en-XA": "ltr",
  "ru": "ltr"
} as const
