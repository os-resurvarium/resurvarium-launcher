// The game's binary config files (game.options, settings, skeletons, materials): a tree of 16-byte entries.
// An entry: u32 value, u8, u8 type (high nibble), u16 count, u32 name offset, u32.

const ENTRY_SIZE = 16;
const TYPE_BOOL = 0x00;
const TYPE_INT = 0x10;
const TYPE_FLOAT = 0x20;
const TYPE_TABLE = 0x30;
const TYPE_LIST = 0x40;
const TYPE_TEXT = 0x50;
const TYPE_VECTOR = 0x70;

// An empty list reads as a table, so anything else counts as no items.
export function asList(value) {
  return Array.isArray(value) ? value : [];
}

export class Config {
  constructor(buffer) {
    this.view = new DataView(buffer);
    this.bytes = new Uint8Array(buffer);
  }

  text(offset) {
    let end = offset;
    while (end < this.bytes.length && this.bytes[end]) {
      end++;
    }
    return new TextDecoder().decode(this.bytes.subarray(offset, end));
  }

  // Reading only the entries asked for keeps game.options cheap.
  child(offset, name) {
    const start = this.view.getUint32(offset, true);
    const count = this.view.getUint16(offset + 6, true);
    for (let index = 0; index < count; index++) {
      const entry = start + ENTRY_SIZE * index;
      if (this.text(this.view.getUint32(entry + 8, true)) === name) {
        return entry;
      }
    }
    return -1;
  }

  value(offset = 0) {
    const raw = this.view.getUint32(offset, true);
    const type = this.view.getUint8(offset + 5) & 0xf0;
    const count = this.view.getUint16(offset + 6, true);
    switch (type) {
      case TYPE_TABLE: return this.table(raw, count);
      case TYPE_LIST: return Array.from({length: count}, (unused, index) => this.value(raw + ENTRY_SIZE * index));
      case TYPE_INT: return this.view.getInt32(offset, true);
      case TYPE_FLOAT: return this.view.getFloat32(offset, true);
      case TYPE_TEXT: return this.text(raw);
      case TYPE_VECTOR: return [0, 1, 2].map(axis => this.view.getFloat32(raw + 4 * axis, true));
      case TYPE_BOOL: return Boolean(raw);
      default: return null;
    }
  }

  table(start, count) {
    const table = {};
    for (let index = 0; index < count; index++) {
      const entry = start + ENTRY_SIZE * index;
      table[this.text(this.view.getUint32(entry + 8, true))] = this.value(entry);
    }
    return table;
  }
}
