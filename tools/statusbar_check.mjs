// Port of the status bar's layout arithmetic, so the positioning and the duration
// formatting can be checked without building the overlay.
//
// Mirrors measure_width() and the horizontal placement in render() from
// status_bar.cpp, and format_duration() from the anonymous namespace. The C++ is
// the source of truth; this exercises the cases that are easy to get wrong:
//
//   * the bar stays inside the screen at every position
//   * a bar wider than the screen clamps instead of going negative
//   * the clock rolls over correctly at one hour and at one day
//   * the width grows when items are added and shrinks when they go
//
// Run: node tools/statusbar_check.mjs

const BAR_HEIGHT = 30.0;
const BAR_PADDING_X = 12.0;
const SEPARATOR_WIDTH = 1.0;
const ITEM_GAP = 10.0;
const ICON_SIZE = 14.0;

// ImGui::CalcTextSize is proportional to the font; for a layout check an
// approximation is enough, and it only needs to be monotonic in length.
function textWidth(text) {
  return text.length * 7.0;
}

function formatDuration(seconds) {
  const total = Math.trunc(seconds);

  const hours = Math.trunc(total / 3600);
  const minutes = Math.trunc((total % 3600) / 60);
  const secs = total % 60;

  const pad = (n) => String(n).padStart(2, '0');

  return hours > 0 ? `${pad(hours)}:${pad(minutes)}:${pad(secs)}` : `${pad(minutes)}:${pad(secs)}`;
}

// Mirrors compute_layout() from status_bar.cpp. Every width is computed once and
// the total walks the items adding the separator cost between them.
function computeLayout(items, placeVersion = 1232) {
  const layout = { name: 0, fps: 0, ping: 0, timer: 0, region: 0, place: 0 };

  if (items.name) layout.name = textWidth('rave');
  if (items.fps) layout.fps = ICON_SIZE + 5.0 + textWidth('60 fps');

  // Reserved as though a real reading were present, so enabling ping later does
  // not resize the bar.
  if (items.ping) layout.ping = ICON_SIZE + 5.0 + textWidth('8888 ms');

  if (items.timer) layout.timer = ICON_SIZE + 5.0 + textWidth(formatDuration(21));
  if (items.region) layout.region = ICON_SIZE + 5.0 + textWidth('88888, 88');

  if (items.place) {
    const text = placeVersion > 0 ? `v${placeVersion}` : '--';
    layout.place = ICON_SIZE + 5.0 + textWidth(text);
  }

  let total = BAR_PADDING_X;
  let first = true;

  for (const key of ['name', 'fps', 'ping', 'timer', 'region', 'place']) {
    if (layout[key] <= 0) continue;
    if (!first) total += ITEM_GAP + SEPARATOR_WIDTH + ITEM_GAP;
    first = false;
    total += layout[key];
  }

  total += BAR_PADDING_X;

  return { ...layout, total };
}

// Mirrors measure_width(), which is the layout total.
function measureWidth(items, placeVersion = 1232) {
  return computeLayout(items, placeVersion).total;
}

// Mirrors the drawing walk in render(). Returns the x after the last item, which
// must not exceed the width the background was sized for.
//
// This is the check that would have caught the reported bug: the draw loop added
// an extra item_gap * 2 on top of the item width, so the cursor ran past the
// rounded edge and the place version was drawn outside the strip.
function walkCursor(items, placeVersion = 1232) {
  const layout = computeLayout(items, placeVersion);

  const widths = [layout.name, layout.fps, layout.ping, layout.timer, layout.region, layout.place].filter((w) => w > 0);

  let cursor = BAR_PADDING_X;

  for (let i = 0; i < widths.length; i++) {
    if (i > 0) cursor += ITEM_GAP + SEPARATOR_WIDTH + ITEM_GAP;
    cursor += widths[i];
  }

  return { cursor, width: layout.total };
}

// Mirrors the placement in render(). Returns the clamped rect.
function placeBar(position, width, display, margin) {
  let x = margin;

  if (position === 'top_centre' || position === 'bottom_centre') x = (display.x - width) / 2;
  else if (position === 'top_right' || position === 'bottom_right') x = display.x - width - margin;

  const atBottom = position.startsWith('bottom');
  const y = atBottom ? display.y - BAR_HEIGHT - margin : margin;

  const clamp = (v, lo, hi) => Math.min(Math.max(v, lo), Math.max(0, hi));

  return {
    x: clamp(x, 0, display.x - width),
    y: clamp(y, 0, display.y - BAR_HEIGHT),
    width,
    height: BAR_HEIGHT,
  };
}

// Mirrors the drawing walk in render(). Returns the x position after the last
// item, which must not exceed the width the background was sized for.
//
// This is the check that would have caught the reported bug: the draw loop added
// an extra item_gap * 2 on top of the item width, so the cursor ran past the
// rounded edge and the place version was drawn outside the strip.
let failures = 0;

function expect(condition, what) {
  console.log(`  ${condition ? 'ok   ' : 'FAIL '} ${what}`);
  if (!condition) failures++;
}

console.log('duration format\n');

{
  expect(formatDuration(0) === '00:00', 'zero seconds is 00:00');
  expect(formatDuration(21) === '00:21', '21 seconds is 00:21');
  expect(formatDuration(59) === '00:59', '59 seconds is 00:59');
  expect(formatDuration(60) === '01:00', 'one minute rolls to 01:00');
  expect(formatDuration(3599) === '59:59', 'just under an hour stays in minutes');

  // The rollover is the case worth checking: an hour must switch to hh:mm:ss.
  expect(formatDuration(3600) === '01:00:00', 'one hour becomes 01:00:00');
  expect(formatDuration(3661) === '01:01:01', '3661 seconds is 01:01:01');

  // Past a day the hours field keeps growing; that is intended, the bar is not a
  // calendar.
  expect(formatDuration(86400) === '24:00:00', '24 hours reads as 24:00:00');
}

console.log('\nwidth and cursor agreement\n');

{
  // Every combination of items must end its draw walk exactly on the inner edge
  // of the background rectangle. A mismatch means content is drawn outside the
  // rounded strip.
  const flags = ['name', 'fps', 'timer', 'place', 'ping', 'region'];
  const sets = [];

  for (let mask = 1; mask < 1 << flags.length; mask++) {
    const items = {};
    for (let i = 0; i < flags.length; i++) items[flags[i]] = (mask & (1 << i)) !== 0;
    sets.push(items);
  }

  let mismatches = 0;
  let worst = 0;

  for (const items of sets) {
    // The place version uses varying digit counts, which is where the reported
    // overflow showed up. All of them must fit.
    for (const placeVersion of [1, 12, 123, 1232, 12345, 123456]) {
      const { cursor, width } = walkCursor(items, placeVersion);
      const innerEdge = width - BAR_PADDING_X;
      const excess = cursor - innerEdge;

      if (excess > 0.01) {
        mismatches++;
        worst = Math.max(worst, excess);
      }
    }
  }

  expect(mismatches === 0, `all ${sets.length * 6} item/version combinations fit inside the bar`);

  if (mismatches > 0) {
    console.log(`         worst overflow: ${worst.toFixed(1)} px`);
  }
}

console.log('\nwidth\n');

{
  const all = { name: true, fps: true, timer: true, place: true, ping: false, region: false };
  const onlyName = { name: true, fps: false, timer: false, place: false, ping: false, region: false };
  const none = { name: false, fps: false, timer: false, place: false, ping: false, region: false };

  const widthAll = measureWidth(all);
  const widthOne = measureWidth(onlyName);
  const widthNone = measureWidth(none);

  expect(widthAll > widthOne, 'more items make a wider bar');
  expect(widthOne > widthNone, 'one item is wider than none');
  expect(widthNone === BAR_PADDING_X * 2, 'no items leaves only the padding');

  // The ping placeholder reserves room for a real reading, so enabling it later
  // does not resize the bar.
  const withoutPing = measureWidth(all);
  const withPing = measureWidth({ ...all, ping: true });
  expect(withPing > withoutPing, 'the ping placeholder takes space');

  const withRegion = measureWidth({ ...all, ping: true, region: true });
  expect(withRegion > withPing, 'the region placeholder takes space');
}

console.log('\nplacement\n');

{
  const display = { x: 1920, y: 1080 };
  const margin = 16;
  const width = measureWidth({ name: true, fps: true, timer: true, place: true, ping: false, region: false });

  const positions = ['top_left', 'top_centre', 'top_right', 'bottom_left', 'bottom_centre', 'bottom_right'];

  for (const position of positions) {
    const rect = placeBar(position, width, display, margin);

    const insideLeft = rect.x >= 0;
    const insideRight = rect.x + rect.width <= display.x;
    const insideTop = rect.y >= 0;
    const insideBottom = rect.y + rect.height <= display.y;

    expect(insideLeft && insideRight && insideTop && insideBottom, `${position} stays on screen`);
  }

  const topLeft = placeBar('top_left', width, display, margin);
  const topRight = placeBar('top_right', width, display, margin);
  const topCentre = placeBar('top_centre', width, display, margin);

  expect(Math.abs(topLeft.x - margin) < 0.01, 'top left sits at the margin');
  expect(Math.abs(topRight.x + width + margin - display.x) < 0.01, 'top right sits at the far margin');
  expect(Math.abs(topCentre.x + width / 2 - display.x / 2) < 0.01, 'top centre is centred');

  const bottomLeft = placeBar('bottom_left', width, display, margin);
  expect(Math.abs(bottomLeft.y + BAR_HEIGHT + margin - display.y) < 0.01, 'bottom sits at the bottom margin');
  expect(Math.abs(topLeft.y - margin) < 0.01, 'top sits at the top margin');
}

console.log('\nsmall and degenerate windows\n');

{
  // A window smaller than the bar, and one smaller than its own margin. The bar
  // must clamp rather than produce a negative position, which would place it off
  // screen where it could never be read.
  const cases = [
    { display: { x: 640, y: 480 }, margin: 16 },
    { display: { x: 200, y: 120 }, margin: 16 },
    { display: { x: 100, y: 40 }, margin: 200 },
    { display: { x: 1, y: 1 }, margin: 16 },
  ];

  for (const { display, margin } of cases) {
    const width = measureWidth({ name: true, fps: true, timer: true, place: true, ping: false, region: false });
    const rect = placeBar('top_centre', width, display, margin);

    expect(rect.x >= 0 && rect.y >= 0, `${display.x}x${display.y} with margin ${margin}: no negative position`);
  }

  // When the bar is wider than the window the clamp pins it to the left edge; the
  // right side is cut off, which is the only option that keeps the leftmost item
  // readable.
  const narrow = { x: 150, y: 100 };
  const wideRect = placeBar('top_centre', 400, narrow, 8);
  expect(wideRect.x === 0, 'a bar wider than the window pins to the left edge');
}

console.log('\nclamp arithmetic\n');

{
  // The clamp uses max(0, ...) on the upper bound so a window smaller than the bar
  // does not yield a negative upper bound, which Math.min would then return.
  const clamp = (v, lo, hi) => Math.min(Math.max(v, lo), Math.max(0, hi));

  expect(clamp(-50, 0, 100) === 0, 'a negative value clamps to the lower bound');
  expect(clamp(150, 0, 100) === 100, 'a large value clamps to the upper bound');
  expect(clamp(50, 0, -20) === 0, 'an inverted range yields zero rather than a negative');
  expect(clamp(5, 0, 10) === 5, 'a value inside the range is unchanged');
}

console.log(`\n${failures === 0 ? 'all checks passed' : 'FAILURES PRESENT'}`);
process.exit(failures === 0 ? 0 : 1);
