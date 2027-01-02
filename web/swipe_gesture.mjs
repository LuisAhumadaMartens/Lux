const SLOP_PX = 14;
const ARM_PX = 72;
const RELEASE_PX = 52;
const EDGE_GUARD_PX = 24;
const DOMINANCE = 2;
const MAGNET_PX = 14;

export class SwipeGesture {
  #contact = null;

  get tracking() {
    return this.#contact !== null;
  }

  get sliding() {
    return this.#contact?.sliding === true;
  }

  begin(event, fullscreen, bounds, point = event) {
    if (this.#contact !== null || event.pointerType !== "touch" || event.isPrimary === false) {
      return false;
    }
    if (fullscreen && (point.clientY < bounds.top + EDGE_GUARD_PX
        || point.clientY > bounds.bottom - EDGE_GUARD_PX)) {
      return false;
    }
    this.#contact = {
      id: event.pointerId, x: point.clientX, y: point.clientY, direction: fullscreen ? 1 : -1,
      sliding: false, armed: false,
    };
    return true;
  }

  #delta(point) {
    const contact = this.#contact;
    return {
      x: Math.abs(point.clientX - contact.x),
      distance: (point.clientY - contact.y) * contact.direction,
    };
  }

  blocksScroll(point) {
    if (this.#contact === null) return false;
    const { x, distance } = this.#delta(point);
    return this.sliding || distance > DOMINANCE * x;
  }

  move(event, point = event) {
    const contact = this.#contact;
    if (contact === null || contact.id !== event.pointerId) return null;
    const { x, distance } = this.#delta(point);
    if (!contact.sliding) {
      if (Math.hypot(x, distance) < SLOP_PX) return null;
      if (distance < DOMINANCE * x) {
        this.cancel();
        return null;
      }
      contact.sliding = true;
    }
    const wasArmed = contact.armed;
    contact.armed = wasArmed ? distance > RELEASE_PX : distance >= ARM_PX;
    return { distance, direction: contact.direction, armed: contact.armed, snapped: contact.armed && !wasArmed };
  }

  end(event, point = event) {
    const contact = this.#contact;
    if (contact === null || contact.id !== event.pointerId) return null;
    const { distance } = this.#delta(point);
    this.cancel();
    if (!contact.sliding) return null;
    return contact.armed ? distance > RELEASE_PX : distance >= ARM_PX;
  }

  cancel() {
    this.#contact = null;
  }
}

export class SlideMotion {
  #offset = 0;
  #velocity = 0;
  #magnet = 0;

  step(elapsed, height, slide) {
    const dt = Math.min(0.034, Math.max(0.001, elapsed / 1000));
    if (slide !== null) {
      const resistance = Math.min(150, Math.max(60, height * 0.22));
      const distance = Math.max(0, slide.distance - SLOP_PX);
      this.#magnet += (Number(slide.armed) - this.#magnet) * (1 - Math.exp(-dt * 18));
      this.#offset = resistance * (1 - Math.exp(-distance * 0.55 / resistance)) + MAGNET_PX * this.#magnet;
      this.#velocity = 0;
    } else {
      const frequency = 20;
      this.#velocity += (-frequency * frequency * this.#offset - 2 * frequency * this.#velocity) * dt;
      this.#offset += this.#velocity * dt;
      this.#magnet = 0;
      if (this.#offset < 0.3) {
        this.#offset = this.#velocity = 0;
      }
    }
    return this.#offset;
  }
}
