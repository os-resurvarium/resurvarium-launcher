// Small helpers for the page's elements (index.html).

export function byId(id) {
  return document.getElementById(id);
}

export function setText(id, text) {
  byId(id).textContent = text;
}

export function setHidden(id, hidden) {
  byId(id).classList.toggle('hidden', Boolean(hidden));
}

// cells: [tag, text, class]
export function listRow(cells) {
  const line = document.createElement('div');
  line.className = 'row_line';
  for (const [tag, text, kind] of cells) {
    const cell = document.createElement(tag);
    cell.textContent = text;
    if (kind) {
      cell.className = kind;
    }
    line.append(cell);
  }
  return line;
}
