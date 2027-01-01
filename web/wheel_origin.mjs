export class WheelOrigin {
  #time = Number.NEGATIVE_INFINITY;
  #used = false;
  #fresh = true;

  observe(event) {
    this.#fresh = this.#used || event.timeStamp - this.#time > 300;
    this.#time = event.timeStamp;
    this.#used = false;
  }

  use() {
    this.#used = true;
  }

  get fresh() {
    return this.#fresh;
  }
}
