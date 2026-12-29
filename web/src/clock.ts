/** Simulated time in Unix seconds, which can be paused, sped up and moved. */
export class SimClock {
  private anchorSim: number;
  private anchorReal: number;
  private speed = 1;
  private stopped = false;

  /** `realNow` gives the real time in seconds; tests pass their own. */
  constructor(private readonly realNow: () => number = () => Date.now() / 1000) {
    this.anchorReal = realNow();
    this.anchorSim = this.anchorReal;
  }

  get now(): number {
    return this.stopped ? this.anchorSim : this.anchorSim + (this.realNow() - this.anchorReal) * this.speed;
  }
  get rate(): number {
    return this.speed;
  }
  get paused(): boolean {
    return this.stopped;
  }
  /** True when showing the real present. */
  get live(): boolean {
    return !this.stopped && this.speed === 1 && Math.abs(this.now - this.realNow()) < 2;
  }

  seek(time: number): void {
    this.anchorSim = time;
    this.anchorReal = this.realNow();
  }
  setRate(rate: number): void {
    this.seek(this.now);
    this.speed = rate;
  }
  setPaused(paused: boolean): void {
    this.seek(this.now);
    this.stopped = paused;
  }
  goLive(): void {
    this.speed = 1;
    this.stopped = false;
    this.seek(this.realNow());
  }
}
