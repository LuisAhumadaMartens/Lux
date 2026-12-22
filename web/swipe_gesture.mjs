export const SWIPE_MIN_DISTANCE_PX = 64;
export const SWIPE_EDGE_GUARD_PX = 24;
export const SWIPE_MAX_DURATION_MS = 1000;
export const SWIPE_DOMINANCE = 2;

export class SwipeGesture {
  #active = null;

  get active() {
    return this.#active !== null;
  }

  begin(event, viewportHeight) {
    if (event.pointerType !== "touch" || event.isPrimary === false) {
      this.cancel();
      return false;
    }
    if (this.#active !== null) {
      this.cancel();
      return false;
    }
    if (event.clientY < SWIPE_EDGE_GUARD_PX || event.clientY > viewportHeight - SWIPE_EDGE_GUARD_PX) {
      return false;
    }
    this.#active = { id: event.pointerId, x: event.clientX, y: event.clientY, time: event.timeStamp };
    return true;
  }

  cancel() {
    this.#active = null;
  }

  end(event) {
    const gesture = this.#active;
    if (gesture === null || gesture.id !== event.pointerId) {
      return null;
    }
    this.#active = null;
    const dx = event.clientX - gesture.x;
    const dy = event.clientY - gesture.y;
    if (event.timeStamp - gesture.time > SWIPE_MAX_DURATION_MS) {
      return null;
    }
    if (Math.abs(dy) < SWIPE_MIN_DISTANCE_PX || Math.abs(dy) < SWIPE_DOMINANCE * Math.abs(dx)) {
      return null;
    }
    return dy < 0 ? "up" : "down";
  }
}
