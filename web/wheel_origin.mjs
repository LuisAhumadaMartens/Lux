export class WheelOrigin {
  #time = Number.NEGATIVE_INFINITY;
  #used = null;
  #previous = null;
  #fresh = true;

  observe(event) {
    this.#fresh = event.timeStamp - this.#time > 300;
    this.#previous = this.#used;
    this.#time = event.timeStamp;
    this.#used = null;
  }

  use(owner) {
    this.#used = owner;
  }

  allows(owner) {
    return this.#fresh || this.#previous === owner;
  }

  continues(owner) {
    return !this.#fresh && this.#previous === owner;
  }
}
