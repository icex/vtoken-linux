// SPDX-License-Identifier: GPL-3.0-or-later
//
// The text inside the signature box. It is laid out here the way Poppler does
// it when vtoken-sign writes the signature, so that the preview shows what the
// file will contain: Helvetica without kerning, lines broken at spaces only,
// as far apart as the font is high, the first baseline one font size below the
// margin. All lengths are in points.

import { formatTime, t } from './texts.js';

/** Width of the grey frame that vtoken-sign draws. */
const FRAME = 1;
/** Between the edge of the box and the text. */
const MARGIN = 2 * FRAME;
const LARGEST = 14;
const SMALLEST = 5;
/** How far letters such as "g" reach below the baseline, in font sizes. */
const DESCENT = 0.22;

const ruler = new OffscreenCanvas(1, 1).getContext('2d');
ruler.font = '1000px Helvetica, Arial, sans-serif';
ruler.fontKerning = 'none';

/** Width of a text in font sizes. */
const widthOf = text => ruler.measureText(text).width / 1000;

/** What fits into a line, in font sizes. Many forms have signature fields without any size. */
const roomIn = (width, size) => Math.max(0, width - 2 * MARGIN) / size;

/** Who signs, when, and if given why and where. */
export function stampText({ name, reason, location }) {
  const lines = [t('stampSigner', { name }), formatTime(new Date())];
  if (reason)
    lines.push(t('stampReason', { reason }));
  if (location)
    lines.push(t('stampLocation', { location }));
  return lines.join('\n');
}

/**
 * Breaks a text into lines of at most the given width in font sizes.
 * `whole` is false if a word had to be broken as well.
 */
function breakLines(text, width) {
  const lines = [];
  let whole = true;
  for (let rest of text.split('\n')) {
    while (widthOf(rest) > width) {
      let end = 1;
      while (widthOf(rest.slice(0, end + 1)) <= width)
        end += 1;
      const space = rest.lastIndexOf(' ', end);
      if (space > 0)
        end = space;
      else
        whole = false;
      lines.push(rest.slice(0, end));
      rest = rest.slice(end).trimStart();
    }
    lines.push(rest);
  }
  return { lines, whole };
}

const heightOf = (lines, size) => (lines.length + DESCENT) * size + 2 * MARGIN;

/** The largest font that lets the text fit into a box, and its lines. */
export function fitStamp(text, { width, height }) {
  for (let size = LARGEST; size > SMALLEST; size -= 0.5) {
    const { lines, whole } = breakLines(text, roomIn(width, size));
    if (whole && heightOf(lines, size) <= height)
      return { size, lines };
  }
  return { size: SMALLEST, lines: breakLines(text, roomIn(width, SMALLEST)).lines };
}

/** The height a box of this width needs at least to show all of the text. */
export function leastHeight(text, width) {
  return heightOf(breakLines(text, roomIn(width, SMALLEST)).lines, SMALLEST);
}

function svgElement(name, attributes) {
  const element = document.createElementNS('http://www.w3.org/2000/svg', name);
  for (const [attribute, value] of Object.entries(attributes))
    element.setAttribute(attribute, value);
  return element;
}

/**
 * Draws the text and its frame into an <svg> that covers a box. The text can be
 * turned clockwise by a multiple of 90 degrees. The size is the one before that.
 */
export function drawStamp(svg, text, { width, height }, rotation = 0) {
  const { size, lines } = fitStamp(text, { width, height });
  const [across, down] = rotation % 180 ? [height, width] : [width, height];
  // In tenths of a point, or a minimum font size set in the browser would
  // enlarge the text.
  svg.setAttribute('viewBox', `0 0 ${across * 10} ${down * 10}`);
  // Turning happens around the top left corner, which takes the text out of the box.
  const back = [[90, 180].includes(rotation) ? across * 10 : 0, [180, 270].includes(rotation) ? down * 10 : 0];
  const content = svgElement('g', { transform: `translate(${back}) rotate(${rotation})` });
  const frame = svgElement('rect', {
    x: FRAME * 5, y: FRAME * 5, 'stroke-width': FRAME * 10,
    width: Math.max(0, width - FRAME) * 10, height: Math.max(0, height - FRAME) * 10,
  });
  content.append(frame, ...lines.map((line, index) => {
    const row = svgElement('text', { x: MARGIN * 10, y: (MARGIN + size * (index + 1)) * 10, 'font-size': size * 10 });
    row.textContent = line;
    return row;
  }));
  svg.replaceChildren(content);
}
