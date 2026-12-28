globalThis.localStorage = globalThis.localStorage || {
  __data: Object.create(null),
  get(key) {
    key = String(key);
    return Object.prototype.hasOwnProperty.call(this.__data, key) ? this.__data[key] : null;
  },
  set(key, value) { this.__data[String(key)] = String(value); },
  remove(key) { delete this.__data[String(key)]; },
  clear() { this.__data = Object.create(null); }
};
globalThis.AnimationEvent = globalThis.AnimationEvent || class AnimationEvent {};
globalThis.MediaPlaybackEvent = globalThis.MediaPlaybackEvent || {
  PLAYBACK_STOPPED: 0,
  PLAYBACK_PLAYING: 1,
  PLAYBACK_PAUSED: 2
};

// Vectors are plain objects: scripts can list, copy and extend them, and one read from a layer is a copy.
// Everything that isn't a number, a vector or a text ends up in the components as it is, which gives NaN later on
(() => {
  const degrees = 180 / Math.PI;
  const names = ['x', 'y', 'z', 'w'];
  const classes = [];

  // these aren't private functions of the class because vectors from the engine don't go through its constructor
  function map(vector, change) {
    const result = new vector.constructor();
    for (const name of result.constructor.components) result[name] = change(vector[name], name);
    return result;
  }

  // a vector with fewer components leaves the others alone
  function combine(vector, value, change) {
    if (typeof value === 'number') return map(vector, (own) => change(own, value));
    const missing = value instanceof Vector ? value.constructor.components.length : 4;
    return map(vector, (own, name) => names.indexOf(name) < missing ? change(own, value[name]) : own);
  }

  function sum(vector, change) {
    return vector.constructor.components.reduce((total, name) => total + change(vector[name], name), 0);
  }

  class Vector {
    length() { return Math.sqrt(this.lengthSqr()); }
    lengthSqr() { return sum(this, (own) => own * own); }
    distance(other) { return Math.sqrt(this.distanceSqr(other)); }
    distanceSqr(other) { return sum(this, (own, name) => (own - other[name]) ** 2); }
    normalize() { return this.divide(this.length()); }
    copy() { return map(this, (own) => own); }
    equals(other) {
      return other instanceof this.constructor && this.constructor.components.every((name) => this[name] === other[name]);
    }
    isFinite() { return this.constructor.components.every((name) => Number.isFinite(this[name])); }
    negate() { return map(this, (own) => -own); }
    add(value) { return combine(this, value, (a, b) => a + b); }
    subtract(value) { return combine(this, value, (a, b) => a - b); }
    multiply(value) { return combine(this, value, (a, b) => a * b); }
    divide(value) { return combine(this, value, (a, b) => a / b); }
    dot(other) { return sum(this, (own, name) => own * other[name]); }
    reflect(normal) { return this.subtract(normal.multiply(2 * this.dot(normal))); }
    project(other) {
      const length = other.lengthSqr();
      return other.multiply(length === 0 ? 0 : this.dot(other) / length);
    }
    mix(other, amount) {
      return map(this, (own, name) => own + (other[name] - own) * (typeof amount === 'number' ? amount : amount[name]));
    }
    min(value) { return combine(this, value, (a, b) => Math.min(a, b)); }
    max(value) { return combine(this, value, (a, b) => Math.max(a, b)); }
    clamp(min, max) { return this.max(min).min(max); }
    abs() { return map(this, Math.abs); }
    sign() { return map(this, Math.sign); }
    round() { return map(this, Math.round); }
    floor() { return map(this, Math.floor); }
    ceil() { return map(this, Math.ceil); }
    fract() { return map(this, (own) => own - Math.floor(own)); }
    mod(value) { return combine(this, value, (a, b) => a - b * Math.floor(a / b)); }
    step(edge) { return combine(this, edge, (a, b) => a < b ? 0 : 1); }
    smoothStep(min, max) {
      const at = (value, name) => typeof value === 'number' ? value : value[name];
      return map(this, (own, name) => {
        const part = Math.min(Math.max((own - at(min, name)) / (at(max, name) - at(min, name)), 0), 1);
        return part * part * (3 - 2 * part);
      });
    }
    toString() { return this.constructor.components.map((name) => this[name]).join(' '); }
  }

  function fill(vector, values) {
    const { components } = vector.constructor;
    const [first, second] = values;
    let from;

    if (first === undefined) from = () => 0;
    else if (typeof first === 'string') {
      const parts = first.split(' ').map(parseFloat);
      from = (name, i) => i < parts.length ? parts[i] : NaN;
    } else if (first instanceof Vector) from = (name) => name in first ? first[name] : 0;
    else if (second === undefined) from = () => first;
    else from = (name, i) => values[i] === undefined ? 0 : values[i];

    components.forEach((name, i) => { vector[name] = from(name, i); });
  }

  globalThis.Vec2 = class Vec2 extends Vector {
    static components = names.slice(0, 2);
    constructor(x, y) { super(); fill(this, [x, y]); }
    perpendicular() { return new Vec2(this.y, -this.x); }
    angle() { return Math.atan2(this.y, this.x) * degrees; }
    angleBetween(other) { return Math.atan2(this.x * other.y - this.y * other.x, this.dot(other)) * degrees; }
    rotate(angle) {
      const sin = Math.sin(angle / degrees);
      const cos = Math.cos(angle / degrees);
      return new Vec2(this.x * cos - this.y * sin, this.x * sin + this.y * cos);
    }
  };

  globalThis.Vec3 = class Vec3 extends Vector {
    static components = names.slice(0, 3);
    constructor(x, y, z) { super(); fill(this, [x, y, z]); }
    static fromSpherical(r, theta, phi) {
      const flat = r * Math.sin(theta / degrees);
      return new Vec3(flat * Math.cos(phi / degrees), r * Math.cos(theta / degrees), flat * Math.sin(phi / degrees));
    }
    toSpherical() {
      const r = this.length();
      return r === 0 ? new Vec3(0, 0, 0)
        : new Vec3(r, Math.acos(this.y / r) * degrees, Math.atan2(this.z, this.x) * degrees);
    }
    cross(other) {
      return new Vec3(this.y * other.z - this.z * other.y, this.z * other.x - this.x * other.z,
        this.x * other.y - this.y * other.x);
    }
    angleBetween(other) {
      const cos = this.dot(other) / (this.length() * other.length());
      return Math.acos(Math.min(Math.max(cos, -1), 1)) * degrees;
    }
    refract(normal, eta) {
      const along = this.dot(normal);
      const rest = 1 - eta * eta * (1 - along * along);
      return rest < 0 ? new Vec3(0, 0, 0)
        : this.multiply(eta).subtract(normal.multiply(eta * along + Math.sqrt(rest)));
    }
  };

  globalThis.Vec4 = class Vec4 extends Vector {
    static components = names.slice();
    constructor(x, y, z, w) { super(); fill(this, [x, y, z, w]); }
  };
})();
