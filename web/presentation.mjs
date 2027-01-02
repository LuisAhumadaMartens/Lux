import { inlineVideoGeometry } from "./ambient_fill.mjs";

export const FullscreenMode = Object.freeze({
  ELEMENT: "element",
  PSEUDO: "pseudo",
  NATIVE_VIDEO: "native-video",
});

const PREFERENCES = Object.freeze({
  auto: "auto",
  element: FullscreenMode.ELEMENT,
  pseudo: FullscreenMode.PSEUDO,
  native_video: FullscreenMode.NATIVE_VIDEO,
});

const PHONE_SHORT_SIDE_CSS_PX = 600;

const mediaSessionHandlers = new WeakMap();

export function isPhone(win = globalThis.window) {
  if (win?.matchMedia?.("(pointer: coarse)")?.matches !== true) {
    return false;
  }
  const { width, height } = win.screen ?? {};
  return Number.isFinite(width) && Number.isFinite(height) && Math.min(width, height) < PHONE_SHORT_SIDE_CSS_PX;
}

export function orientationLockFor(preference, videoWidth, videoHeight) {
  if (preference === "landscape") {
    return "landscape";
  }
  if (preference === "content" && videoWidth > 0 && videoHeight > 0) {
    return videoHeight > videoWidth ? "portrait" : "landscape";
  }
  return null;
}

export function resolveFullscreenMode({
  preference = "auto", element, pseudo, nativeVideo, videoPresentable = true, phone = false, adActive = false,
  preferNativeVideo = phone,
}) {
  const wanted = PREFERENCES[preference] ?? "auto";
  const canPresentVideo = nativeVideo && videoPresentable && !adActive;
  if (wanted === FullscreenMode.NATIVE_VIDEO && canPresentVideo) {
    return FullscreenMode.NATIVE_VIDEO;
  }
  if (wanted === FullscreenMode.PSEUDO && pseudo) {
    return FullscreenMode.PSEUDO;
  }
  if (wanted === FullscreenMode.ELEMENT && element) {
    return FullscreenMode.ELEMENT;
  }
  if (phone && canPresentVideo && (preferNativeVideo || !element)) {
    return FullscreenMode.NATIVE_VIDEO;
  }
  if (element) {
    return FullscreenMode.ELEMENT;
  }
  if (pseudo && (phone || nativeVideo)) {
    return FullscreenMode.PSEUDO;
  }
  return null;
}

function unsupported(message) {
  return new DOMException(message, "NotSupportedError");
}

export class PresentationController {
  #host;
  #dialog;
  #setPseudoLayout;
  #setTurned;
  #video;
  #canvas;
  #document;
  #window;
  #setting;
  #adActive;
  #videoVisible;
  #requestElement;
  #report;
  #reportError;
  #prepareNativeVideo;
  #emit;
  #intent;
  #hint;
  #phone;
  #presentation = "inline";
  #pseudo = false;
  #nativeVideo = false;
  #nativeEntryPending = false;
  #nativeEntryTransition = null;
  #overlayBreak = false;
  #adHandoff = null;
  #adExitTimer = null;
  #hintTimer = null;
  #hintEligible = false;
  #pictureInPicture = false;
  #documentWindow = null;
  #canvasHome = null;
  #scrollRestore = null;
  #orientationLocked = false;
  #orientationRequested = null;
  #transition = 0;
  #attached = false;
  #autoEnter = false;
  #mediaSessionHandler = null;
  #portrait = null;
  #listeners = [];

  constructor({
    host, dialog, setPseudoLayout, video, canvas = null, setting, adActive, videoVisible, requestElement, report,
    reportError = () => {}, prepareNativeVideo = () => {}, emit, intent,
    hint, phone = () => false, setTurned = () => {},
    document: doc = globalThis.document, window: win = globalThis.window,
  }) {
    this.#host = host;
    this.#dialog = dialog;
    this.#setPseudoLayout = setPseudoLayout;
    this.#setTurned = setTurned;
    this.#video = video;
    this.#canvas = canvas;
    this.#document = doc;
    this.#window = win;
    this.#setting = setting;
    this.#adActive = adActive;
    this.#videoVisible = videoVisible;
    this.#requestElement = requestElement;
    this.#report = report;
    this.#reportError = reportError;
    this.#prepareNativeVideo = prepareNativeVideo;
    this.#emit = emit;
    this.#intent = intent;
    this.#hint = hint;
    this.#phone = phone;
    this.#syncVideo();
  }

  attach() {
    if (this.#attached) {
      return;
    }
    this.#attached = true;
    this.#presentation = "inline";
    const doc = this.#document;
    const video = this.#video;
    this.#listen(doc, "fullscreenchange", () => this.#onChange());
    this.#listen(doc, "webkitfullscreenchange", () => this.#onChange());
    this.#listen(doc, "visibilitychange", () => this.#onVisibility());
    this.#listen(this.#dialog, "close", () => this.#onDialogClose());
    this.#listen(video, "enterpictureinpicture", () => this.#onPictureInPicture(true));
    this.#listen(video, "leavepictureinpicture", () => this.#onPictureInPicture(false));
    this.#listen(video, "webkitbeginfullscreen", () => this.#onNativeVideo(true));
    this.#listen(video, "webkitendfullscreen", () => this.#onNativeVideo(false));
    this.#listen(video, "webkitfullscreenerror", (event) => this.#onNativeEntryError(event.error
      ?? new DOMException("Native video fullscreen was refused", "NotAllowedError")));
    const onPictureResize = () => this.#onPictureResize();
    this.#listen(video, "lux-mse-rotation", onPictureResize);
    this.#listen(video, "resize", onPictureResize);
    this.#listen(video, "loadedmetadata", onPictureResize);
    if (this.#canvas !== null) {
      this.#listen(this.#canvas, "resize", onPictureResize);
    }
    this.refresh();
  }

  detach() {
    if (!this.#attached) {
      return;
    }
    this.#attached = false;
    for (const [target, type, listener] of this.#listeners) {
      target.removeEventListener(type, listener);
    }
    this.#listeners = [];
    this.#setAutoEnter(false);
    this.#leavePseudo();
    this.#unwatchOrientation();
    this.#unlockOrientation();
    this.#setTurned(false);
    this.#closeDocumentWindow();
    this.#nativeVideo = false;
    this.#nativeEntryPending = false;
    this.#nativeEntryTransition = null;
    this.#overlayBreak = false;
    this.#clearAdExitTimer();
    this.#adHandoff = null;
    this.#pictureInPicture = false;
  }

  refresh() {
    this.#syncVideo();
    if (this.#attached) {
      this.#setAutoEnter(this.#host.isConnected
        && this.#setting("ui.pip.auto_enter") === true && this.pictureInPictureAvailable);
    }
  }

  release() {
    this.#cancelAdHandoff();
    const pseudo = this.#pseudo;
    this.#setAutoEnter(false);
    this.#leavePseudo();
    if (pseudo) {
      this.#publish(this.presentation, true);
    }
  }

  get fullscreenMode() {
    if (this.#nativeVideo) {
      return FullscreenMode.NATIVE_VIDEO;
    }
    if (this.#pseudo) {
      return FullscreenMode.PSEUDO;
    }
    if (this.#elementFullscreen()) {
      return FullscreenMode.ELEMENT;
    }
    return this.#resolve();
  }

  get fullscreen() {
    return this.#nativeVideo || this.#pseudo || this.#elementFullscreen();
  }

  get pictureInPicture() {
    return this.#pictureInPicture;
  }

  get pictureInPictureAvailable() {
    if (this.#videoVisible()) {
      return this.#pictureInPictureAllowed();
    }
    return this.#documentPictureInPictureAllowed();
  }

  get presentation() {
    if (this.#pictureInPicture) {
      return "picture_in_picture";
    }
    return this.fullscreen ? "fullscreen" : "inline";
  }

  async enterFullscreen(options, transition = (change) => change(), pageFallback = this.#phone()) {
    if (this.fullscreen || this.#scrollRestore !== null) {
      return;
    }
    let mode = this.#resolve();
    if (mode === null) {
      throw unsupported("Fullscreen is not available");
    }
    const pictureInPictureExit = this.#pictureInPicture ? this.exitPictureInPicture() : null;
    const token = this.#begin();
    if (mode === FullscreenMode.ELEMENT) {
      try {
        await this.#requestElement(options);
      } catch (error) {
        if (!pageFallback || token !== this.#transition) {
          throw error;
        }
        mode = typeof this.#dialog.showModal === "function" ? FullscreenMode.PSEUDO : null;
        if (mode === null) {
          throw error;
        }
      }
    }
    if (mode === FullscreenMode.ELEMENT) {
      this.#lockOrientation();
    } else if (mode === FullscreenMode.NATIVE_VIDEO) {
      this.#adHandoff = null;
      this.#nativeEntryPending = true;
      this.#nativeEntryTransition = transition;
      try {
        this.#prepareNativeVideo();
      } catch (error) {
        this.#reportError(error);
      }
      try {
        const request = this.#video.webkitEnterFullscreen();
        if (request !== null && request !== undefined && typeof request.then === "function") {
          Promise.resolve(request).catch((error) => this.#onNativeEntryError(error));
        }
      } catch (error) {
        this.#nativeEntryPending = false;
        this.#nativeEntryTransition = null;
        this.#reportError(error);
        if (typeof this.#dialog.showModal !== "function") {
          throw error;
        }
        mode = FullscreenMode.PSEUDO;
      }
    }
    if (mode === FullscreenMode.PSEUDO) {
      transition(() => {
        this.#enterPseudo();
        this.#notifyHostFullscreenChange();
      });
    }
    if (pictureInPictureExit !== null) {
      try {
        await pictureInPictureExit;
      } catch (error) {
        this.#reportError(error);
      }
    }
    this.#settle(token);
  }

  async exitFullscreen(transition = (change) => change()) {
    this.#cancelAdHandoff();
    if (!this.fullscreen) {
      return;
    }
    const token = this.#begin();
    const pseudo = this.#pseudo;
    if (pseudo) {
      transition(() => {
        this.#leavePseudo();
        this.#notifyHostFullscreenChange();
      });
    }
    if (this.#nativeVideo) {
      this.#video.webkitExitFullscreen?.();
    } else if (!pseudo) {
      const doc = this.#document;
      const scope = this.#host.getRootNode?.() ?? doc;
      const exit = scope.fullscreenElement == null && scope.webkitFullscreenElement === this.#host
        ? doc.webkitExitFullscreen ?? doc.exitFullscreen
        : doc.exitFullscreen ?? doc.webkitExitFullscreen;
      await exit.call(doc);
    }
    this.#settle(token);
  }

  async enterPictureInPicture() {
    if (!this.pictureInPictureAvailable) {
      throw unsupported("Picture-in-Picture is not available");
    }
    if (this.#inPictureInPicture()) {
      return;
    }
    if (this.#videoVisible()) {
      await this.#video.requestPictureInPicture();
      return;
    }
    await this.#enterDocumentPictureInPicture();
  }

  async exitPictureInPicture() {
    if (this.#documentWindow !== null) {
      this.#closeDocumentWindow();
      return;
    }
    if (this.#inPictureInPicture()) {
      await this.#document.exitPictureInPicture();
    }
  }

  sync(force) {
    this.#publish(this.presentation, force);
  }

  #listen(target, type, listener) {
    target.addEventListener(type, listener);
    this.#listeners.push([target, type, listener]);
  }

  #resolve(allowElement = true) {
    const doc = this.#document;
    const video = this.#video;
    const prototype = this.#window.Element?.prototype;
    const element = (doc.fullscreenEnabled === true && typeof prototype?.requestFullscreen === "function")
      || (doc.webkitFullscreenEnabled === true && typeof prototype?.webkitRequestFullscreen === "function");
    const phone = this.#phone();
    const preference = this.#setting("ui.fullscreen.mode") ?? "auto";
    const automatic = PREFERENCES[preference] === undefined || PREFERENCES[preference] === "auto";
    const pseudo = typeof this.#dialog.showModal === "function";
    const resolved = resolveFullscreenMode({
      preference,
      element: allowElement && element,
      pseudo,
      phone,
      preferNativeVideo: typeof video.webkitSetPresentationMode === "function",
      nativeVideo: typeof video.webkitEnterFullscreen === "function",
      videoPresentable: this.#videoVisible() && (video.webkitSupportsFullscreen !== false || (phone && automatic))
        && inlineVideoGeometry(video).rotation === 0,
      adActive: this.#adActive(),
    });
    return resolved ?? (pseudo && this.#setting("ui.fullscreen.swipe_gesture") === true ? FullscreenMode.PSEUDO : null);
  }

  #elementFullscreen() {
    const scope = this.#host.getRootNode?.() ?? this.#document;
    return (scope.fullscreenElement ?? scope.webkitFullscreenElement) === this.#host;
  }

  #inPictureInPicture() {
    if (this.#documentWindow !== null) {
      return true;
    }
    const scope = this.#video.getRootNode?.() ?? this.#document;
    return scope.pictureInPictureElement === this.#video;
  }

  #pictureInPictureAllowed() {
    return this.#setting("ui.pip.enabled") !== false
      && this.#document.pictureInPictureEnabled === true
      && typeof this.#video.requestPictureInPicture === "function";
  }

  #documentPictureInPictureAllowed() {
    return this.#setting("ui.pip.enabled") !== false
      && this.#canvas !== null
      && typeof this.#window.documentPictureInPicture?.requestWindow === "function";
  }

  async #enterDocumentPictureInPicture() {
    const canvas = this.#canvas;
    const box = canvas.getBoundingClientRect();
    const size = {};
    if (box.width > 0 && box.height > 0) {
      size.width = Math.round(box.width);
      size.height = Math.round(box.height);
    }
    const pip = await this.#window.documentPictureInPicture.requestWindow(size);
    if (this.#documentWindow !== null || !this.#attached) {
      pip.close();
      return;
    }
    const styles = [["display", "block"], ["width", "100vw"], ["height", "100vh"], ["object-fit", "contain"]];
    this.#canvasHome = {
      parent: canvas.parentNode,
      next: canvas.nextSibling,
      style: styles.map(([property]) => [
        property, canvas.style.getPropertyValue(property), canvas.style.getPropertyPriority(property),
      ]),
    };
    this.#documentWindow = pip;
    pip.addEventListener("pagehide", () => this.#onDocumentWindowClosed(pip), { once: true });
    pip.document.body.style.setProperty("margin", "0");
    pip.document.body.style.setProperty("background", "black");
    for (const [property, value] of styles) {
      canvas.style.setProperty(property, value);
    }
    pip.document.body.append(canvas);
    this.#onPictureInPicture(true);
  }

  #closeDocumentWindow() {
    const pip = this.#documentWindow;
    if (pip === null) {
      return;
    }
    this.#restoreCanvas();
    pip.close();
  }

  #onDocumentWindowClosed(pip) {
    if (this.#documentWindow !== pip) {
      return;
    }
    this.#restoreCanvas();
  }

  #restoreCanvas() {
    const home = this.#canvasHome;
    this.#documentWindow = null;
    this.#canvasHome = null;
    if (home === null) {
      return;
    }
    const canvas = this.#canvas;
    for (const [property, value, priority] of home.style) {
      canvas.style.setProperty(property, value, priority);
    }
    if (home.parent !== null) {
      home.parent.insertBefore(canvas, home.next !== null && home.next.parentNode === home.parent ? home.next : null);
    }
    if (this.#attached) {
      this.#onPictureInPicture(false);
    }
  }

  #syncVideo() {
    this.#video.disablePictureInPicture = !this.#pictureInPictureAllowed();
  }

  #setAutoEnter(wanted) {
    if (wanted === this.#autoEnter) {
      return;
    }
    this.#autoEnter = wanted;
    if ("autoPictureInPicture" in this.#video) {
      this.#video.autoPictureInPicture = wanted;
    }
    const previousHandler = this.#mediaSessionHandler;
    this.#mediaSessionHandler = null;
    const session = this.#window.navigator?.mediaSession;
    if (session === undefined || typeof session.setActionHandler !== "function") {
      return;
    }
    try {
      if (wanted) {
        const handler = (details) => {
          if (mediaSessionHandlers.get(session) !== handler) {
            return;
          }
          this.refresh();
          if (this.#autoEnter) {
            this.#intent(details?.enterPictureInPictureReason === "contentoccluded" ? "APP_BACKGROUNDED" : "ENTER_PIP");
          }
        };
        session.setActionHandler("enterpictureinpicture", handler);
        mediaSessionHandlers.set(session, handler);
        this.#mediaSessionHandler = handler;
      } else if (mediaSessionHandlers.get(session) === previousHandler) {
        mediaSessionHandlers.delete(session);
        session.setActionHandler("enterpictureinpicture", null);
      }
    } catch {
      return;
    }
  }

  #onVisibility() {
    this.refresh();
    if (!this.#autoEnter) {
      return;
    }
    this.#intent(this.#document.visibilityState === "hidden" ? "APP_BACKGROUNDED" : "APP_FOREGROUNDED");
  }

  #onChange() {
    if (this.#pictureInPicture) {
      return;
    }
    const current = this.presentation;
    const changed = current !== this.#presentation;
    if (this.#elementFullscreen()) {
      this.#watchOrientation();
    } else if (!this.#pseudo) {
      this.#unwatchOrientation();
      this.#unlockOrientation();
      this.refreshOrientation();
    }
    this.#publish(current, false);
    if (changed) {
      this.#settle(this.#begin());
    }
  }

  #onPictureInPicture(entered) {
    this.#pictureInPicture = entered;
    if (entered) {
      this.#cancelAdHandoff();
    }
    this.#publish(this.presentation, true);
  }

  updateAdBreak() {
    this.refreshOrientation();
    const active = this.#adActive();
    if (active === this.#overlayBreak) {
      return;
    }
    this.#overlayBreak = active;
    if (active && this.#nativeVideo) {
      this.#leaveNativeForAd();
    } else if (!active && this.#adHandoff === "ad-dialog") {
      this.#restoreContentFullscreen();
    }
  }

  #clearAdExitTimer() {
    if (this.#adExitTimer !== null) {
      this.#window.clearTimeout(this.#adExitTimer);
      this.#adExitTimer = null;
    }
  }

  #cancelAdHandoff() {
    this.#clearAdExitTimer();
    if (this.#adHandoff === "restoring-native" || this.#adHandoff === "cancelled-restore") {
      this.#adHandoff = "cancelled-restore";
    } else {
      this.#adHandoff = null;
    }
  }

  #leaveNativeForAd() {
    if (this.#adHandoff === "leaving-native") {
      return;
    }
    this.#adHandoff = "leaving-native";
    this.#requestAdExit(true);
  }

  #requestAdExit(canRetry) {
    this.#adExitTimer = this.#window.setTimeout(() => {
      this.#clearAdExitTimer();
      if (this.#video.webkitDisplayingFullscreen === false) {
        this.#onNativeVideo(false);
      } else if (canRetry && this.#adActive()) {
        this.#requestAdExit(false);
      } else {
        this.#adHandoff = null;
        this.#leavePseudo();
      }
    }, 1000);
    this.#tryExitNative();
  }

  #tryExitNative() {
    try {
      this.#video.webkitExitFullscreen();
    } catch {
      return;
    }
  }

  #restoreContentFullscreen() {
    this.#adHandoff = null;
    if (this.#pictureInPicture || !this.#dialog.open || !this.#pseudo || this.#resolve() !== FullscreenMode.NATIVE_VIDEO) {
      return;
    }
    this.#adHandoff = "restoring-native";
    try {
      this.#video.webkitEnterFullscreen();
    } catch {
      this.#adHandoff = null;
    }
  }

  #onNativeVideo(entered) {
    if (this.#nativeVideo === entered) {
      return;
    }
    this.#nativeVideo = entered;
    this.#nativeEntryPending = false;
    this.#nativeEntryTransition = null;
    if (entered) {
      if (this.#adHandoff === "cancelled-restore"
          || (this.#adHandoff === "restoring-native" && (!this.#dialog.open || this.#pictureInPicture))) {
        this.#adHandoff = null;
        this.#tryExitNative();
      } else if (this.#adActive()) {
        this.#leaveNativeForAd();
      } else if (this.#adHandoff !== "leaving-native") {
        this.#adHandoff = null;
        this.#leavePseudo();
      }
      if (!this.#nativeVideo) {
        return;
      }
    } else if (this.#adHandoff === "leaving-native") {
      this.#clearAdExitTimer();
      this.#adHandoff = "ad-dialog";
      try {
        if (!this.#pseudo) {
          this.#enterPseudo();
        }
      } catch {
        this.#adHandoff = null;
      }
    }
    this.#settle(this.#begin());
    this.#notifyHostFullscreenChange();
    if (!entered && this.#adHandoff === "ad-dialog" && !this.#adActive()) {
      this.#restoreContentFullscreen();
    }
  }

  #onNativeEntryError(error) {
    if (!this.#nativeEntryPending) {
      return;
    }
    this.#nativeEntryPending = false;
    const transition = this.#nativeEntryTransition ?? ((change) => change());
    this.#nativeEntryTransition = null;
    this.#reportError(error);
    if (!this.#attached || typeof this.#dialog.showModal !== "function") {
      return;
    }
    try {
      transition(() => {
        this.#enterPseudo();
        this.#notifyHostFullscreenChange();
      });
    } catch (fallbackError) {
      this.#reportError(fallbackError);
    }
  }

  #onDialogClose() {
    if (!this.#pseudo || this.#dialog.open) {
      return;
    }
    this.#cancelAdHandoff();
    this.#leavePseudo();
    this.#notifyHostFullscreenChange();
  }

  #notifyHostFullscreenChange() {
    this.#onChange();
    this.#host.dispatchEvent(new Event("fullscreenchange", { bubbles: true, composed: true }));
  }

  #publish(presentation, force) {
    if (!force && presentation === this.#presentation) {
      return;
    }
    this.#presentation = presentation;
    this.#report(presentation);
  }

  #enterPseudo() {
    const { style } = this.#document.documentElement;
    const lock = [
      ["overflow-x", "hidden"],
      ["overflow-y", "hidden"],
      ["overscroll-behavior-x", "none"],
      ["overscroll-behavior-y", "none"],
    ];
    this.#scrollRestore = lock.map(([property]) => [
      property, style.getPropertyValue(property), style.getPropertyPriority(property),
    ]);
    for (const [property, value] of lock) {
      style.setProperty(property, value, "important");
    }
    this.#setPseudoLayout(true);
    try {
      this.#dialog.showModal();
    } catch (error) {
      this.#restoreInlineLayout();
      throw error;
    }
    if (this.#scrollRestore === null) {
      return;
    }
    this.#pseudo = true;
    this.#lockOrientation();
    this.#watchOrientation();
  }

  #leavePseudo() {
    if (!this.#pseudo && this.#scrollRestore === null) {
      return;
    }
    this.#pseudo = false;
    if (this.#dialog.open) {
      this.#dialog.close();
    }
    this.#restoreInlineLayout();
    this.#unlockOrientation();
    this.#unwatchOrientation();
  }

  #restoreInlineLayout() {
    this.#setPseudoLayout(false);
    const saved = this.#scrollRestore;
    this.#scrollRestore = null;
    if (saved !== null) {
      const { style } = this.#document.documentElement;
      for (const [property, value, priority] of saved) {
        style.setProperty(property, value, priority);
      }
    }
    this.refreshOrientation();
  }

  #orientation() {
    return this.#window.screen?.orientation;
  }

  #pictureGeometry() {
    if (this.#videoVisible() || this.#canvas === null) {
      return inlineVideoGeometry(this.#video);
    }
    return this.#canvas.luxPicture ?? { width: 0, height: 0 };
  }

  #lockOrientation() {
    const orientation = this.#orientation();
    const { width, height } = this.#pictureGeometry();
    const wanted = this.#phone()
      ? orientationLockFor(this.#setting("ui.fullscreen.lock_orientation"), width, height)
      : null;
    if (wanted === null || typeof orientation?.lock !== "function") {
      this.refreshOrientation(true);
      return;
    }
    if (this.#orientationRequested?.wanted === wanted) {
      return;
    }
    const request = { wanted };
    this.#orientationRequested = request;
    orientation.lock(wanted).then(
      () => {
        if (this.fullscreen && this.#orientationRequested !== request) {
          return;
        }
        this.#orientationLocked = true;
        this.refreshOrientation();
        if (!this.fullscreen) {
          this.#unlockOrientation();
        }
      },
      () => {
        if (this.#orientationRequested === request) {
          request.failed = true;
          this.#orientationLocked = false;
          this.refreshOrientation(true);
        }
      },
    );
  }

  #unlockOrientation() {
    this.#orientationRequested = null;
    if (!this.#orientationLocked) {
      return;
    }
    this.#orientationLocked = false;
    try {
      this.#orientation()?.unlock();
    } catch {
      return;
    }
  }

  #onPictureResize() {
    if ((this.#pseudo || this.#elementFullscreen()) && this.#setting("ui.fullscreen.lock_orientation") === "content") {
      this.#lockOrientation();
    }
    this.refreshOrientation();
  }

  orientationSettingChanged() {
    this.#unlockOrientation();
    if (this.#pseudo || this.#elementFullscreen()) this.#lockOrientation();
    this.refreshOrientation();
  }

  #watchOrientation() {
    const query = this.#window.matchMedia?.("(orientation: portrait)");
    if (query === undefined || query === null || this.#portrait !== null) {
      return;
    }
    const listener = () => this.refreshOrientation();
    query.addEventListener("change", listener);
    this.#portrait = { query, listener };
    this.refreshOrientation();
  }

  #unwatchOrientation() {
    if (this.#portrait !== null) {
      this.#portrait.query.removeEventListener("change", this.#portrait.listener);
      this.#portrait = null;
    }
  }

  refreshOrientation(animate = false) {
    const { width, height } = this.#pictureGeometry();
    const preference = this.#setting("ui.fullscreen.lock_orientation");
    const portrait = this.#portrait?.query.matches === true;
    const ad = this.#adActive();
    const lockUnavailable = typeof this.#orientation()?.lock !== "function" || this.#orientationRequested?.failed === true;
    const turned = (this.#pseudo || this.#elementFullscreen()) && portrait && this.#phone()
      && width > height && height > 0 && !ad && lockUnavailable
      && orientationLockFor(preference, width, height) === "landscape";
    this.#setTurned(turned, animate);
    const eligible = this.#pseudo && portrait && !turned && !ad && preference !== "none"
      && height > 0 && width >= height && !this.#orientationLocked;
    if (!eligible) {
      this.dismissHint();
    } else if (!this.#hintEligible) {
      this.#hint(true);
      this.#hintTimer = this.#window.setTimeout(() => this.dismissHint(), 3500);
    }
    this.#hintEligible = eligible;
  }

  dismissHint() {
    if (this.#hintTimer !== null) {
      this.#window.clearTimeout(this.#hintTimer);
      this.#hintTimer = null;
    }
    this.#hint(false);
  }

  #begin() {
    this.#transition += 1;
    return this.#transition;
  }

  #settle(token) {
    const win = this.#window;
    const frames = (count, done) => {
      if (count === 0) {
        done();
        return;
      }
      win.requestAnimationFrame(() => frames(count - 1, done));
    };
    frames(2, () => {
      if (token !== this.#transition) {
        return;
      }
      const box = (this.#pseudo ? this.#dialog : this.#host).getBoundingClientRect();
      this.#emit("presentationresize", {
        presentation: this.presentation,
        fullscreenMode: this.fullscreen ? this.fullscreenMode : null,
        width: box.width,
        height: box.height,
      });
    });
  }
}
