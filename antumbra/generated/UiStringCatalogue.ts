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
  | "control.cancel"
  | "control.fullscreen"
  | "control.go_live"
  | "control.live"
  | "control.mute"
  | "control.pause"
  | "control.pip"
  | "control.play"
  | "control.play_now"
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
  | "menu.codec"
  | "menu.literal"
  | "menu.picture"
  | "menu.quality"
  | "menu.quality.auto"
  | "menu.speed"
  | "menu.speed.normal"
  | "menu.subtitles"
  | "notice.behind_live"
  | "notice.dismiss"
  | "notice.hdr_lost"
  | "notice.incomplete"
  | "notice.live_ended"
  | "notice.subtitles"
  | "notice.up_next"
  | "notice.up_next_in"
  | "statistics.close"
  | "statistics.code"
  | "statistics.copied"
  | "statistics.copy"
  | "statistics.progress"
  | "statistics.swipe"
  | "time.behind_live"
  | "value.live"
  | "value.muted"
  | "value.percent"
  | "value.time_of_total"

export const uiStrings = {
  "ad.countdown": {
    "ar-XB": "[{seconds, plural, one {Skip in # second} other {Skip in # seconds}}]",
    "ca": "{seconds, plural, one {Omet en # segon} other {Omet en # segons}}",
    "en": "{seconds, plural, one {Skip in # second} other {Skip in # seconds}}",
    "en-XA": "[{seconds, plural, one {Skíp íñ # séçóñd} other {Skíp íñ # séçóñds}} ~~~]",
    "es": "{seconds, plural, one {Omitir en # segundo} other {Omitir en # segundos}}",
    "ru": "{seconds, plural, one {Пропустить через # секунду} few {Пропустить через # секунды} many {Пропустить через # секунд} other {Пропустить через # секунды}}"
  },
  "ad.countdown_compact": {
    "ar-XB": "[Skip in {seconds}]",
    "ca": "Omet en {seconds}",
    "en": "Skip in {seconds}",
    "en-XA": "[Skíp íñ {seconds} ~~~]",
    "es": "Omitir en {seconds}",
    "ru": "Пропустить через {seconds} с"
  },
  "ad.pod_position": {
    "ar-XB": "[Ad {index} of {count}]",
    "ca": "Anunci {index} de {count}",
    "en": "Ad {index} of {count}",
    "en-XA": "[Ád {index} óf {count} ~~~]",
    "es": "Anuncio {index} de {count}",
    "ru": "Реклама {index} из {count}"
  },
  "ad.pod_position_compact": {
    "ar-XB": "[Ad {index}/{count}]",
    "ca": "Anunci {index}/{count}",
    "en": "Ad {index}/{count}",
    "en-XA": "[Ád {index}/{count} ~~~]",
    "es": "Anuncio {index}/{count}",
    "ru": "Реклама {index}/{count}"
  },
  "announce.ad_started": {
    "ar-XB": "[Advertisement]",
    "ca": "Anunci",
    "en": "Advertisement",
    "en-XA": "[Ádvértíséméñt ~~~]",
    "es": "Anuncio",
    "ru": "Реклама"
  },
  "announce.behind_live_edge": {
    "ar-XB": "[Behind live]",
    "ca": "Amb retard respecte al directe",
    "en": "Behind live",
    "en-XA": "[Béhíñd lívé ~~~]",
    "es": "Con retraso respecto al vivo",
    "ru": "Отставание от прямого эфира"
  },
  "announce.error": {
    "ar-XB": "[Playback error {code}]",
    "ca": "Error de reproducció {code}",
    "en": "Playback error {code}",
    "en-XA": "[Pláýbáçk érrór {code} ~~~]",
    "es": "Error de reproducción {code}",
    "ru": "Ошибка воспроизведения {code}"
  },
  "announce.live_edge": {
    "ar-XB": "[Live]",
    "ca": "En directe",
    "en": "Live",
    "en-XA": "[Lívé ~~~]",
    "es": "En vivo",
    "ru": "В прямом эфире"
  },
  "announce.pause": {
    "ar-XB": "[Paused]",
    "ca": "En pausa",
    "en": "Paused",
    "en-XA": "[Páúséd ~~~]",
    "es": "En pausa",
    "ru": "Пауза"
  },
  "announce.play": {
    "ar-XB": "[Playing]",
    "ca": "S’està reproduint",
    "en": "Playing",
    "en-XA": "[Pláýíñg ~~~]",
    "es": "Reproduciendo",
    "ru": "Воспроизведение"
  },
  "announce.seeked": {
    "ar-XB": "[Playback position changed to {position_s, plural, one {# second} other {# seconds}}]",
    "ca": "La posició de reproducció ha canviat a {position_s, plural, one {# segon} other {# segons}}",
    "en": "Playback position changed to {position_s, plural, one {# second} other {# seconds}}",
    "en-XA": "[Pláýbáçk pósítíóñ çháñgéd tó {position_s, plural, one {# séçóñd} other {# séçóñds}} ~~~]",
    "es": "La posición de reproducción cambió a {position_s, plural, one {# segundo} other {# segundos}}",
    "ru": "Позиция воспроизведения изменена на {position_s, plural, one {# секунду} few {# секунды} many {# секунд} other {# секунды}}"
  },
  "control.ad_learn_more": {
    "ar-XB": "[Learn more]",
    "ca": "Més informació",
    "en": "Learn more",
    "en-XA": "[Léárñ móré ~~~]",
    "es": "Más información",
    "ru": "Подробнее"
  },
  "control.cancel": {
    "ar-XB": "[Cancel]",
    "ca": "Cancel·la",
    "en": "Cancel",
    "en-XA": "[Çáñçél ~~~]",
    "es": "Cancelar",
    "ru": "Отмена"
  },
  "control.fullscreen": {
    "ar-XB": "[Full screen]",
    "ca": "Pantalla completa",
    "en": "Full screen",
    "en-XA": "[Fúll sçrééñ ~~~]",
    "es": "Pantalla completa",
    "ru": "На весь экран"
  },
  "control.go_live": {
    "ar-XB": "[Go to live]",
    "ca": "Ves al directe",
    "en": "Go to live",
    "en-XA": "[Gó tó lívé ~~~]",
    "es": "Ir al vivo",
    "ru": "Перейти в эфир"
  },
  "control.live": {
    "ar-XB": "[LIVE]",
    "ca": "EN DIRECTE",
    "en": "LIVE",
    "en-XA": "[LÍVÉ ~~~]",
    "es": "EN VIVO",
    "ru": "В ЭФИРЕ"
  },
  "control.mute": {
    "ar-XB": "[Mute]",
    "ca": "Silencia",
    "en": "Mute",
    "en-XA": "[Múté ~~~]",
    "es": "Silenciar",
    "ru": "Выключить звук"
  },
  "control.pause": {
    "ar-XB": "[Pause]",
    "ca": "Posa en pausa",
    "en": "Pause",
    "en-XA": "[Páúsé ~~~]",
    "es": "Pausar",
    "ru": "Пауза"
  },
  "control.pip": {
    "ar-XB": "[Picture in picture]",
    "ca": "Imatge en imatge",
    "en": "Picture in picture",
    "en-XA": "[Píçtúré íñ píçtúré ~~~]",
    "es": "Imagen en imagen",
    "ru": "Картинка в картинке"
  },
  "control.play": {
    "ar-XB": "[Play]",
    "ca": "Reprodueix",
    "en": "Play",
    "en-XA": "[Pláý ~~~]",
    "es": "Reproducir",
    "ru": "Воспроизвести"
  },
  "control.play_now": {
    "ar-XB": "[Play now]",
    "ca": "Reprodueix ara",
    "en": "Play now",
    "en-XA": "[Pláý ñów ~~~]",
    "es": "Reproducir ahora",
    "ru": "Смотреть сейчас"
  },
  "control.replay": {
    "ar-XB": "[Replay]",
    "ca": "Torna-ho a veure",
    "en": "Replay",
    "en-XA": "[Répláý ~~~]",
    "es": "Volver a ver",
    "ru": "Воспроизвести снова"
  },
  "control.seek": {
    "ar-XB": "[Seek]",
    "ca": "Posició",
    "en": "Seek",
    "en-XA": "[Séék ~~~]",
    "es": "Posición",
    "ru": "Перемотка"
  },
  "control.settings": {
    "ar-XB": "[Settings]",
    "ca": "Configuració",
    "en": "Settings",
    "en-XA": "[Séttíñgs ~~~]",
    "es": "Configuración",
    "ru": "Настройки"
  },
  "control.skip_ad": {
    "ar-XB": "[Skip ad]",
    "ca": "Omet l’anunci",
    "en": "Skip ad",
    "en-XA": "[Skíp ád ~~~]",
    "es": "Omitir anuncio",
    "ru": "Пропустить рекламу"
  },
  "control.volume": {
    "ar-XB": "[Volume]",
    "ca": "Volum",
    "en": "Volume",
    "en-XA": "[Vólúmé ~~~]",
    "es": "Volumen",
    "ru": "Громкость"
  },
  "error.code_1001.advice": {
    "ar-XB": "[Check your connection, then try again.]",
    "ca": "Comprova la connexió i torna-ho a provar.",
    "en": "Check your connection, then try again.",
    "en-XA": "[Çhéçk ýóúr çóññéçtíóñ, théñ trý ágáíñ. ~~~]",
    "es": "Revisa tu conexión y vuelve a intentarlo.",
    "ru": "Проверьте подключение и попробуйте ещё раз."
  },
  "error.code_1001.title": {
    "ar-XB": "[Can’t connect]",
    "ca": "No hi ha connexió",
    "en": "Can’t connect",
    "en-XA": "[Çáñ’t çóññéçt ~~~]",
    "es": "No hay conexión",
    "ru": "Не удалось подключиться"
  },
  "error.code_1002.advice": {
    "ar-XB": "[Your account or region may not include it.]",
    "ca": "Potser el teu compte o la teva regió no l’inclouen.",
    "en": "Your account or region may not include it.",
    "en-XA": "[Yóúr áççóúñt ór régíóñ máý ñót íñçlúdé ít. ~~~]",
    "es": "Es posible que tu cuenta o región no lo incluya.",
    "ru": "Возможно, оно недоступно для вашей учётной записи или в вашем регионе."
  },
  "error.code_1002.title": {
    "ar-XB": "[You can’t watch this video]",
    "ca": "No pots veure aquest vídeo",
    "en": "You can’t watch this video",
    "en-XA": "[Yóú çáñ’t wátçh thís vídéó ~~~]",
    "es": "No puedes ver este video",
    "ru": "Вы не можете посмотреть это видео"
  },
  "error.code_1006.advice": {
    "ar-XB": "[It may have been moved or removed.]",
    "ca": "Potser s’ha mogut o s’ha eliminat.",
    "en": "It may have been moved or removed.",
    "en-XA": "[Ít máý hávé bééñ móvéd ór rémóvéd. ~~~]",
    "es": "Es posible que se haya movido o eliminado.",
    "ru": "Возможно, его переместили или удалили."
  },
  "error.code_1006.title": {
    "ar-XB": "[This video isn’t available]",
    "ca": "Aquest vídeo no està disponible",
    "en": "This video isn’t available",
    "en-XA": "[Thís vídéó ísñ’t áváíláblé ~~~]",
    "es": "Este video no está disponible",
    "ru": "Видео недоступно"
  },
  "error.code_1010.advice": {
    "ar-XB": "[Try again in a moment.]",
    "ca": "Torna-ho a provar d’aquí a un moment.",
    "en": "Try again in a moment.",
    "en-XA": "[Trý ágáíñ íñ á móméñt. ~~~]",
    "es": "Vuelve a intentarlo en un momento.",
    "ru": "Попробуйте ещё раз через минуту."
  },
  "error.code_1010.title": {
    "ar-XB": "[The service is busy]",
    "ca": "El servei està ocupat",
    "en": "The service is busy",
    "en-XA": "[Thé sérvíçé ís búsý ~~~]",
    "es": "El servicio está ocupado",
    "ru": "Сервис занят"
  },
  "error.code_3001.advice": {
    "ar-XB": "[The file can’t be read.]",
    "ca": "El fitxer no es pot llegir.",
    "en": "The file can’t be read.",
    "en-XA": "[Thé fílé çáñ’t bé réád. ~~~]",
    "es": "El archivo no se puede leer.",
    "ru": "Не удалось прочитать файл."
  },
  "error.code_3001.title": {
    "ar-XB": "[This video is damaged]",
    "ca": "Aquest vídeo està malmès",
    "en": "This video is damaged",
    "en-XA": "[Thís vídéó ís dámágéd ~~~]",
    "es": "Este video está dañado",
    "ru": "Видео повреждено"
  },
  "error.code_4001.advice": {
    "ar-XB": "[Try another browser or device.]",
    "ca": "Prova amb un altre navegador o dispositiu.",
    "en": "Try another browser or device.",
    "en-XA": "[Trý áñóthér brówsér ór dévíçé. ~~~]",
    "es": "Prueba con otro navegador o dispositivo.",
    "ru": "Попробуйте другой браузер или устройство."
  },
  "error.code_4001.title": {
    "ar-XB": "[This device can’t play this video]",
    "ca": "Aquest dispositiu no pot reproduir aquest vídeo",
    "en": "This device can’t play this video",
    "en-XA": "[Thís dévíçé çáñ’t pláý thís vídéó ~~~]",
    "es": "Este dispositivo no puede reproducir este video",
    "ru": "Устройство не может воспроизвести это видео"
  },
  "error.code_5001.advice": {
    "ar-XB": "[It can’t be unlocked on this device or account.]",
    "ca": "No es pot desbloquejar en aquest dispositiu o amb aquest compte.",
    "en": "It can’t be unlocked on this device or account.",
    "en-XA": "[Ít çáñ’t bé úñlóçkéd óñ thís dévíçé ór áççóúñt. ~~~]",
    "es": "No se puede desbloquear en este dispositivo o con esta cuenta.",
    "ru": "Его нельзя разблокировать на этом устройстве или с этой учётной записью."
  },
  "error.code_5001.title": {
    "ar-XB": "[This video is protected]",
    "ca": "Aquest vídeo està protegit",
    "en": "This video is protected",
    "en-XA": "[Thís vídéó ís prótéçtéd ~~~]",
    "es": "Este video está protegido",
    "ru": "Видео защищено"
  },
  "error.copied": {
    "ar-XB": "[Copied]",
    "ca": "Copiat",
    "en": "Copied",
    "en-XA": "[Çópíéd ~~~]",
    "es": "Copiado",
    "ru": "Скопировано"
  },
  "error.copy_code": {
    "ar-XB": "[{code}, copy]",
    "ca": "{code}, copia",
    "en": "{code}, copy",
    "en-XA": "[{code}, çópý ~~~]",
    "es": "{code}, copiar",
    "ru": "{code}, скопировать"
  },
  "error.generic.advice": {
    "ar-XB": "[Close the video and open it again.]",
    "ca": "Tanca el vídeo i torna’l a obrir.",
    "en": "Close the video and open it again.",
    "en-XA": "[Çlósé thé vídéó áñd ópéñ ít ágáíñ. ~~~]",
    "es": "Cierra el video y vuelve a abrirlo.",
    "ru": "Закройте видео и откройте его снова."
  },
  "error.generic.title": {
    "ar-XB": "[Something went wrong]",
    "ca": "Alguna cosa ha anat malament",
    "en": "Something went wrong",
    "en-XA": "[Sóméthíñg wéñt wróñg ~~~]",
    "es": "Algo salió mal",
    "ru": "Что-то пошло не так"
  },
  "error.leave_fullscreen": {
    "ar-XB": "[Leave full screen]",
    "ca": "Surt de la pantalla completa",
    "en": "Leave full screen",
    "en-XA": "[Léávé fúll sçrééñ ~~~]",
    "es": "Salir de pantalla completa",
    "ru": "Выйти из полноэкранного режима"
  },
  "error.message": {
    "ar-XB": "[{category, select, network {Network error {code}.} decode {Decoder error {code}.} other {Playback stopped. Error {code}.}}]",
    "ca": "{category, select, network {Error de xarxa {code}.} decode {Error del descodificador {code}.} other {La reproducció s’ha aturat. Error {code}.}}",
    "en": "{category, select, network {Network error {code}.} decode {Decoder error {code}.} other {Playback stopped. Error {code}.}}",
    "en-XA": "[{category, select, network {Ñétwórk érrór {code}.} decode {Déçódér érrór {code}.} other {Pláýbáçk stóppéd. Érrór {code}.}} ~~~]",
    "es": "{category, select, network {Error de red {code}.} decode {Error del decodificador {code}.} other {La reproducción se detuvo. Error {code}.}}",
    "ru": "{category, select, network {Ошибка сети {code}.} decode {Ошибка декодирования {code}.} other {Воспроизведение остановлено. Ошибка {code}.}}"
  },
  "error.retry": {
    "ar-XB": "[Try again]",
    "ca": "Torna-ho a provar",
    "en": "Try again",
    "en-XA": "[Trý ágáíñ ~~~]",
    "es": "Reintentar",
    "ru": "Попробовать ещё раз"
  },
  "error.title": {
    "ar-XB": "[Playback error]",
    "ca": "Error de reproducció",
    "en": "Playback error",
    "en-XA": "[Pláýbáçk érrór ~~~]",
    "es": "Error de reproducción",
    "ru": "Ошибка воспроизведения"
  },
  "menu.audio": {
    "ar-XB": "[Audio]",
    "ca": "Àudio",
    "en": "Audio",
    "en-XA": "[Áúdíó ~~~]",
    "es": "Audio",
    "ru": "Звук"
  },
  "menu.captions": {
    "ar-XB": "[Captions]",
    "ca": "Subtítols",
    "en": "Captions",
    "en-XA": "[Çáptíóñs ~~~]",
    "es": "Subtítulos",
    "ru": "Субтитры"
  },
  "menu.captions.off": {
    "ar-XB": "[Off]",
    "ca": "Desactivats",
    "en": "Off",
    "en-XA": "[Óff ~~~]",
    "es": "Desactivados",
    "ru": "Выкл."
  },
  "menu.close": {
    "ar-XB": "[Close]",
    "ca": "Tanca",
    "en": "Close",
    "en-XA": "[Çlósé ~~~]",
    "es": "Cerrar",
    "ru": "Закрыть"
  },
  "menu.codec": {
    "ar-XB": "[Codec]",
    "ca": "Còdec",
    "en": "Codec",
    "en-XA": "[Çódéç ~~~]",
    "es": "Códec",
    "ru": "Кодек"
  },
  "menu.literal": {
    "ar-XB": "[{text}]",
    "ca": "{text}",
    "en": "{text}",
    "en-XA": "[{text} ~~~]",
    "es": "{text}",
    "ru": "{text}"
  },
  "menu.picture": {
    "ar-XB": "[Picture]",
    "ca": "Imatge",
    "en": "Picture",
    "en-XA": "[Píçtúré ~~~]",
    "es": "Imagen",
    "ru": "Изображение"
  },
  "menu.quality": {
    "ar-XB": "[Quality]",
    "ca": "Qualitat",
    "en": "Quality",
    "en-XA": "[Qúálítý ~~~]",
    "es": "Calidad",
    "ru": "Качество"
  },
  "menu.quality.auto": {
    "ar-XB": "[Auto]",
    "ca": "Auto",
    "en": "Auto",
    "en-XA": "[Áútó ~~~]",
    "es": "Auto",
    "ru": "Авто"
  },
  "menu.speed": {
    "ar-XB": "[Speed]",
    "ca": "Velocitat",
    "en": "Speed",
    "en-XA": "[Spééd ~~~]",
    "es": "Velocidad",
    "ru": "Скорость"
  },
  "menu.speed.normal": {
    "ar-XB": "[Normal]",
    "ca": "Normal",
    "en": "Normal",
    "en-XA": "[Ñórmál ~~~]",
    "es": "Normal",
    "ru": "Обычная"
  },
  "menu.subtitles": {
    "ar-XB": "[Subtitles]",
    "ca": "Subtítols",
    "en": "Subtitles",
    "en-XA": "[Súbtítlés ~~~]",
    "es": "Subtítulos",
    "ru": "Субтитры"
  },
  "notice.behind_live": {
    "ar-XB": "[That part is no longer available. Playing the oldest one.]",
    "ca": "Aquesta part ja no està disponible. Es reprodueix la més antiga.",
    "en": "That part is no longer available. Playing the oldest one.",
    "en-XA": "[Thát párt ís ñó lóñgér áváíláblé. Pláýíñg thé óldést óñé. ~~~]",
    "es": "Esa parte ya no está disponible. Se reproduce la más antigua.",
    "ru": "Этот фрагмент больше недоступен. Воспроизводится самый ранний."
  },
  "notice.dismiss": {
    "ar-XB": "[Dismiss]",
    "ca": "Descarta",
    "en": "Dismiss",
    "en-XA": "[Dísmíss ~~~]",
    "es": "Descartar",
    "ru": "Закрыть"
  },
  "notice.hdr_lost": {
    "ar-XB": "[HDR isn’t available on this screen now. Playing in SDR.]",
    "ca": "HDR ja no està disponible en aquesta pantalla. Es reprodueix en SDR.",
    "en": "HDR isn’t available on this screen now. Playing in SDR.",
    "en-XA": "[HDR ísñ’t áváíláblé óñ thís sçrééñ ñów. Pláýíñg íñ SDR. ~~~]",
    "es": "HDR ya no está disponible en esta pantalla. Se reproduce en SDR.",
    "ru": "HDR сейчас недоступен на этом экране. Воспроизводится в SDR."
  },
  "notice.incomplete": {
    "ar-XB": "[This video is incomplete. It ends at {time}.]",
    "ca": "Aquest vídeo està incomplet. Acaba a {time}.",
    "en": "This video is incomplete. It ends at {time}.",
    "en-XA": "[Thís vídéó ís íñçómplété. Ít éñds át {time}. ~~~]",
    "es": "Este video está incompleto. Termina en {time}.",
    "ru": "Это видео неполное. Оно заканчивается на {time}."
  },
  "notice.live_ended": {
    "ar-XB": "[This live stream has ended]",
    "ca": "L’emissió en directe ha acabat",
    "en": "This live stream has ended",
    "en-XA": "[Thís lívé stréám hás éñdéd ~~~]",
    "es": "La transmisión en vivo terminó",
    "ru": "Прямая трансляция завершена"
  },
  "notice.subtitles": {
    "ar-XB": "[Subtitles can’t be shown.]",
    "ca": "No es poden mostrar els subtítols.",
    "en": "Subtitles can’t be shown.",
    "en-XA": "[Súbtítlés çáñ’t bé shówñ. ~~~]",
    "es": "No se pueden mostrar los subtítulos.",
    "ru": "Не удаётся показать субтитры."
  },
  "notice.up_next": {
    "ar-XB": "[Up next]",
    "ca": "A continuació",
    "en": "Up next",
    "en-XA": "[Úp ñéxt ~~~]",
    "es": "A continuación",
    "ru": "Далее"
  },
  "notice.up_next_in": {
    "ar-XB": "[Up next in {seconds}]",
    "ca": "A continuació en {seconds}",
    "en": "Up next in {seconds}",
    "en-XA": "[Úp ñéxt íñ {seconds} ~~~]",
    "es": "A continuación en {seconds}",
    "ru": "Далее через {seconds}"
  },
  "statistics.close": {
    "ar-XB": "[Close statistics]",
    "ca": "Tanca les estadístiques",
    "en": "Close statistics",
    "en-XA": "[Çlósé státístíçs ~~~]",
    "es": "Cerrar estadísticas",
    "ru": "Закрыть статистику"
  },
  "statistics.code": {
    "ar-XB": "[Statistics code]",
    "ca": "Codi d’estadístiques",
    "en": "Statistics code",
    "en-XA": "[Státístíçs çódé ~~~]",
    "es": "Código de estadísticas",
    "ru": "Код статистики"
  },
  "statistics.copied": {
    "ar-XB": "[Copied]",
    "ca": "Copiat",
    "en": "Copied",
    "en-XA": "[Çópíéd ~~~]",
    "es": "Copiado",
    "ru": "Скопировано"
  },
  "statistics.copy": {
    "ar-XB": "[Copy all]",
    "ca": "Copia-ho tot",
    "en": "Copy all",
    "en-XA": "[Çópý áll ~~~]",
    "es": "Copiar todo",
    "ru": "Скопировать всё"
  },
  "statistics.progress": {
    "ar-XB": "[{entered} of {total}]",
    "ca": "{entered} de {total}",
    "en": "{entered} of {total}",
    "en-XA": "[{entered} óf {total} ~~~]",
    "es": "{entered} de {total}",
    "ru": "{entered} из {total}"
  },
  "statistics.swipe": {
    "ar-XB": "[Swipe]",
    "ca": "Llisca",
    "en": "Swipe",
    "en-XA": "[Swípé ~~~]",
    "es": "Desliza",
    "ru": "Смахните"
  },
  "time.behind_live": {
    "ar-XB": "[-{clock}]",
    "ca": "-{clock}",
    "en": "-{clock}",
    "en-XA": "[-{clock} ~~~]",
    "es": "-{clock}",
    "ru": "-{clock}"
  },
  "value.live": {
    "ar-XB": "[Live, {behind_s, plural, one {# second} other {# seconds}} behind]",
    "ca": "En directe, {behind_s, plural, one {# segon} other {# segons}} de retard",
    "en": "Live, {behind_s, plural, one {# second} other {# seconds}} behind",
    "en-XA": "[Lívé, {behind_s, plural, one {# séçóñd} other {# séçóñds}} béhíñd ~~~]",
    "es": "En vivo, {behind_s, plural, one {# segundo} other {# segundos}} de retraso",
    "ru": "Прямой эфир, отставание на {behind_s, plural, one {# секунду} few {# секунды} many {# секунд} other {# секунды}}"
  },
  "value.muted": {
    "ar-XB": "[Muted]",
    "ca": "Silenciat",
    "en": "Muted",
    "en-XA": "[Mútéd ~~~]",
    "es": "Silenciado",
    "ru": "Без звука"
  },
  "value.percent": {
    "ar-XB": "[{percent}%]",
    "ca": "{percent}%",
    "en": "{percent}%",
    "en-XA": "[{percent}% ~~~]",
    "es": "{percent} %",
    "ru": "{percent}%"
  },
  "value.time_of_total": {
    "ar-XB": "[{elapsed_s, plural, one {# second} other {# seconds}} of {total_s, plural, one {# second} other {# seconds}}]",
    "ca": "{elapsed_s, plural, one {# segon} other {# segons}} de {total_s, plural, one {# segon} other {# segons}}",
    "en": "{elapsed_s, plural, one {# second} other {# seconds}} of {total_s, plural, one {# second} other {# seconds}}",
    "en-XA": "[{elapsed_s, plural, one {# séçóñd} other {# séçóñds}} óf {total_s, plural, one {# séçóñd} other {# séçóñds}} ~~~]",
    "es": "{elapsed_s, plural, one {# segundo} other {# segundos}} de {total_s, plural, one {# segundo} other {# segundos}}",
    "ru": "{elapsed_s, plural, one {# секунда} few {# секунды} many {# секунд} other {# секунды}} из {total_s, plural, one {# секунды} few {# секунд} many {# секунд} other {# секунд}}"
  }
} as const

export const uiLocaleDirections = {
  "ar-XB": "rtl",
  "ca": "ltr",
  "en": "ltr",
  "en-XA": "ltr",
  "es": "ltr",
  "ru": "ltr"
} as const
