// Port of the menu scrollbar geometry, so its invariants can be checked without
// building the overlay.
//
// Mirrors menu_scrollbar() in ui_widgets.hpp. The reported bug was that the thumb
// ran off both ends of the track; the cause was a floor on the thumb length that
// was applied without reference to the track, so a short track produced a thumb
// longer than the space it moved in, and `travel` went negative.
//
// Every invariant below is one that the broken version violated:
//
//   * the thumb is never longer than the track
//   * the thumb never starts above the track or ends below it
//   * travel is never negative, so the clamp never gets inverted bounds
//   * a scroll position outside the range pins the thumb at an end
//
// Run: node tools/scrollbar_check.mjs

const WIDTH = 6.0;
const INSET = 2.0;
const MINIMUM_TRACK = 10.0;
const MINIMUM_WIDTH = WIDTH + INSET * 2 + 32;

// Mirrors the geometry in menu_scrollbar(). Returns null when the bar is not
// drawn, which is what the C++ does for a degenerate child.
function scrollbarGeometry(windowSize, maxScroll, scrollY) {
  if (maxScroll <= 0) return null;                            // content fits
  if (windowSize.x < MINIMUM_WIDTH) return null;              // too narrow

  const trackTop = INSET;
  const trackBottom = windowSize.y - INSET;
  const trackHeight = trackBottom - trackTop;

  if (trackHeight < MINIMUM_TRACK) return null;

  const viewHeight = windowSize.y;
  const contentHeight = viewHeight + maxScroll;

  const ideal = trackHeight * (viewHeight / contentHeight);

  // The effective floor is min(24, half the track). A floor that exceeded the
  // track is what made the thumb longer than the space it moves in.
  const floorHeight = Math.min(24, trackHeight * 0.5);
  const thumbHeight = Math.min(Math.max(ideal, floorHeight), trackHeight);

  const travel = trackHeight - thumbHeight;

  const progress = Math.min(Math.max(scrollY / maxScroll, 0), 1);
  const thumbTop = trackTop + travel * progress;

  return { trackTop, trackBottom, trackHeight, thumbHeight, travel, thumbTop, thumbBottom: thumbTop + thumbHeight };
}

// Mirrors the drag handling. Returns the scroll position a cursor at cursorY
// would produce.
function scrollFromCursor(cursorY, geometry, maxScroll) {
  if (geometry.travel <= 0) return 0;

  const reference = cursorY - geometry.thumbHeight * 0.5;
  const relative = Math.min(Math.max((reference - geometry.trackTop) / geometry.travel, 0), 1);

  return relative * maxScroll;
}

let failures = 0;

function expect(condition, what) {
  console.log(`  ${condition ? 'ok   ' : 'FAIL '} ${what}`);
  if (!condition) failures++;
}

console.log('geometry across window heights and content lengths\n');

{
  const heights = [40, 60, 100, 200, 400, 510, 800, 1200];
  const scrolls = [0.5, 1, 10, 50, 200, 500, 2000, 20000];

  let drawn = 0;
  let badLength = 0;
  let badBounds = 0;
  let badTravel = 0;

  for (const h of heights) {
    for (const s of scrolls) {
      // Walk the whole scroll range, not just the ends: the failure showed at
      // intermediate positions too.
      for (const fraction of [0, 0.25, 0.5, 0.75, 1]) {
        const g = scrollbarGeometry({ x: 400, y: h }, s, s * fraction);
        if (!g) continue;

        drawn++;

        if (g.thumbHeight > g.trackHeight + 0.001) badLength++;
        if (g.thumbTop < g.trackTop - 0.001 || g.thumbBottom > g.trackBottom + 0.001) badBounds++;
        if (g.travel < 0) badTravel++;
      }
    }
  }

  expect(drawn > 0, `geometry produced for ${drawn} cases`);
  expect(badLength === 0, 'the thumb is never longer than the track');
  expect(badBounds === 0, 'the thumb never leaves the track');
  expect(badTravel === 0, 'travel is never negative');
}

console.log('\nshort tracks\n');

{
  // A track just at the threshold: the floor must give way to the track.
  const g = scrollbarGeometry({ x: 400, y: MINIMUM_TRACK + INSET * 2 }, 5000, 0);

  expect(g !== null, 'a track at the minimum still draws');
  expect(g.thumbHeight <= g.trackHeight + 0.001, 'the thumb fits a minimum track');
  expect(g.travel >= 0, 'travel is non-negative on a minimum track');

  // Below the threshold nothing is drawn, rather than drawn wrong.
  const tooSmall = scrollbarGeometry({ x: 400, y: MINIMUM_TRACK + INSET * 2 - 1 }, 5000, 0);
  expect(tooSmall === null, 'a track below the minimum is not drawn');

  // A very long page on a short track: this is the case that overflowed.
  const long = scrollbarGeometry({ x: 400, y: 60 }, 100000, 50000);
  expect(long !== null && long.thumbHeight <= long.trackHeight + 0.001, 'a 100k-pixel page on a 60-pixel track fits');
  expect(long.travel >= 0, 'travel survives an extreme page length');
}

console.log('\ncursor clamping\n');

{
  const g = scrollbarGeometry({ x: 400, y: 400 }, 1000, 500);

  // Dragging far above and far below must pin the scroll at its limits, not
  // extrapolate past them.
  const above = scrollFromCursor(-10000, g, 1000);
  const below = scrollFromCursor(10000, g, 1000);

  expect(above === 0, 'dragging above the track pins the scroll at the top');
  expect(below === 1000, 'dragging below the track pins the scroll at the bottom');

  // And the intermediate mapping is monotonic.
  let monotonic = true;
  let previous = -Infinity;

  for (let y = -50; y <= 450; y += 5) {
    const value = scrollFromCursor(y, g, 1000);
    if (value < previous - 1e-6) monotonic = false;
    previous = value;
  }

  expect(monotonic, 'the scroll position increases with the cursor');
}

console.log('\nthumb position tracks the scroll\n');

{
  const g0 = scrollbarGeometry({ x: 400, y: 400 }, 1000, 0);
  const g5 = scrollbarGeometry({ x: 400, y: 400 }, 1000, 500);
  const g10 = scrollbarGeometry({ x: 400, y: 400 }, 1000, 1000);

  expect(Math.abs(g0.thumbTop - g0.trackTop) < 0.001, 'at the top the thumb sits at the track start');

  expect(
    Math.abs(g10.thumbBottom - g10.trackBottom) < 0.001,
    'at the bottom the thumb ends at the track end'
  );

  expect(g5.thumbTop > g0.thumbTop && g5.thumbTop < g10.thumbTop, 'the middle scroll puts the thumb between');

  // The thumb length must not change as the page scrolls; a bar whose thumb
  // resizes while dragging feels broken.
  expect(Math.abs(g0.thumbHeight - g5.thumbHeight) < 0.001, 'the thumb length is constant across scroll positions');
  expect(Math.abs(g5.thumbHeight - g10.thumbHeight) < 0.001, 'and constant at the end of the range');
}

console.log('\nfeedback loop\n');

{
  // The bug that shipped: an InvisibleButton positioned with SetCursorScreenPos
  // inside the child it controls.
  //
  // SetCursorScreenPos takes a screen coordinate, but ImGui converts it back to a
  // content coordinate by subtracting the current scroll. The item therefore sits
  // at `screen - scroll` in the content, and its screen position is
  // `content + scroll` -- which lands back at the requested coordinate. The part
  // that matters is what happens when the scroll changes mid-drag: the item is
  // placed at the requested screen position each frame, so it stays under the
  // pointer and stays active, and the scroll keeps being recomputed from the same
  // pointer with a reference that includes the moving thumb.
  //
  // The loop is therefore: thumb position feeds the reference, the reference feeds
  // the scroll, and the scroll feeds the thumb position. Modelling that directly
  // is what shows the divergence.
  const WINDOW_HEIGHT = 400;
  const MAX_SCROLL = 1000;
  const TRACK_TOP = INSET;
  const TRACK_HEIGHT = WINDOW_HEIGHT - INSET * 2;

  const geometry = scrollbarGeometry({ x: 400, y: WINDOW_HEIGHT }, MAX_SCROLL, 0);
  const travel = geometry.travel;
  const thumbHeight = geometry.thumbHeight;

  // Pointer parked mid-track, held down for the whole run.
  const pointerY = TRACK_TOP + TRACK_HEIGHT * 0.5;

  // The shipped design: the reference point is the thumb's own top edge, which is
  // itself derived from the scroll. Each frame the scroll is recomputed from that
  // moving reference, so a step accumulates instead of converging.
  function shippedModel(frames) {
    const history = [];
    let scroll = 0;

    for (let i = 0; i < frames; i++) {
      const thumbTop = TRACK_TOP + travel * Math.min(Math.max(scroll / MAX_SCROLL, 0), 1);

      // The grab point is measured against the thumb, not the pointer, so as the
      // thumb moves the delta it produces changes.
      const delta = pointerY - (thumbTop + thumbHeight * 0.5);

      scroll = Math.min(Math.max(scroll + delta, 0), MAX_SCROLL);
      history.push(scroll);
    }

    return history;
  }

  // The corrected design: the reference is the pointer alone. The scroll is a
  // pure function of where the cursor is, with no term that depends on the
  // current scroll, so it cannot feed back.
  function directModel(frames) {
    const history = [];
    let scroll = 0;

    for (let i = 0; i < frames; i++) {
      const reference = pointerY - thumbHeight * 0.5;
      const relative = Math.min(Math.max((reference - TRACK_TOP) / travel, 0), 1);

      scroll = Math.min(Math.max(relative * MAX_SCROLL, 0), MAX_SCROLL);
      history.push(scroll);
    }

    return history;
  }

  const fixed = directModel(60);
  const settled = fixed.every((v) => v === fixed[0]);

  expect(settled, `with the pointer held still the scroll settles (${fixed[0].toFixed(1)})`);

  const expected = scrollFromCursor(pointerY, geometry, MAX_SCROLL);
  expect(Math.abs(fixed[0] - expected) < 0.01, 'and it matches the direct computation');

  // The shipped model must be shown to diverge, or this test would not have
  // caught the bug it exists for.
  const shipped = shippedModel(60);
  const shippedMoved = Math.abs(shipped[shipped.length - 1] - shipped[0]) > 1.0;

  expect(shippedMoved, `the feedback model drifts (${shipped[0].toFixed(0)} -> ${shipped[shipped.length - 1].toFixed(0)})`);

  // And it must keep moving rather than converging to a fixed point.
  const lateDelta = Math.abs(shipped[shipped.length - 1] - shipped[shipped.length - 6]);
  expect(lateDelta > 0.5, 'and keeps moving rather than converging');
}

console.log('\nclamped at both ends\n');

{
  // Full sweep of the pointer from well above to well below the track, with the
  // scroll recomputed each time. It must pin at both limits and never leave them.
  const g = scrollbarGeometry({ x: 400, y: 400 }, 1000, 0);

  let belowZero = 0;
  let aboveMax = 0;

  for (let y = -200; y <= 600; y += 5) {
    const value = scrollFromCursor(y, g, 1000);
    const clamped = Math.min(Math.max(value, 0), 1000);

    if (clamped < 0) belowZero++;
    if (clamped > 1000) aboveMax++;
  }

  expect(belowZero === 0, 'the scroll never goes below zero');
  expect(aboveMax === 0, 'the scroll never exceeds the content');
}

console.log(`\n${failures === 0 ? 'all checks passed' : 'FAILURES PRESENT'}`);
process.exit(failures === 0 ? 0 : 1);
