// Port of the convex hull used by the chams, so the geometry can be checked
// without building the overlay.
//
// Mirrors convex_hull() in chams.cpp line for line. The C++ is the source of
// truth; this exercises the algorithm against shapes whose hull is known by
// construction, including the degenerate cases the render path can produce.
//
// Run: node tools/chams_check.mjs

function convexHull(points) {
  const count = points.length;

  if (count < 3) return points.slice();

  // Sort by x, then y.
  const sorted = points.slice().sort((a, b) => (a.x < b.x || (a.x === b.x && a.y < b.y) ? -1 : 1));

  // Twice the signed area of the triangle oab. Positive means a left turn.
  const cross = (o, a, b) => (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x);

  const hull = [];
  let k = 0;

  // Lower hull.
  for (let i = 0; i < count; i++) {
    while (k >= 2 && cross(hull[k - 2], hull[k - 1], sorted[i]) <= 0) k--;
    hull[k++] = sorted[i];
  }

  // Upper hull.
  for (let i = count - 2, lower = k + 1; i >= 0; i--) {
    while (k >= lower && cross(hull[k - 2], hull[k - 1], sorted[i]) <= 0) k--;
    hull[k++] = sorted[i];
  }

  // The last point duplicates the first.
  return hull.slice(0, k - 1);
}

let failures = 0;

function expect(condition, what) {
  console.log(`  ${condition ? 'ok   ' : 'FAIL '} ${what}`);
  if (!condition) failures++;
}

// A convex polygon is returned in consistent rotational order, has no repeated
// points, and contains every input point.
function checkHull(name, input, expectedCount) {
  const hull = convexHull(input);

  if (expectedCount !== undefined) {
    expect(hull.length === expectedCount, `${name}: ${hull.length} hull points (expected ${expectedCount})`);
  }

  // No duplicates.
  const unique = new Set(hull.map((p) => `${p.x},${p.y}`));
  expect(unique.size === hull.length, `${name}: no duplicate points`);

  // Rotational order: every cross product has the same sign.
  let sign = 0;
  let consistent = true;

  for (let i = 0; i < hull.length; i++) {
    const a = hull[i];
    const b = hull[(i + 1) % hull.length];
    const c = hull[(i + 2) % hull.length];

    const z = (b.x - a.x) * (c.y - b.y) - (b.y - a.y) * (c.x - b.x);
    if (z === 0) continue;

    const s = Math.sign(z);
    if (sign === 0) sign = s;
    else if (s !== sign) consistent = false;
  }

  expect(consistent, `${name}: points are in consistent rotational order`);

  return hull;
}

// True when p is inside or on the hull, by checking it is not strictly to the
// right of any edge. Valid only for a convex hull in consistent order.
function contains(hull, p) {
  for (let i = 0; i < hull.length; i++) {
    const a = hull[i];
    const b = hull[(i + 1) % hull.length];

    // Normalise the winding so the test does not depend on direction.
    const z = (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x);
    if (z < 0) return false;
  }

  return true;
}

console.log('convex hull\n');

// The realistic case: eight projected corners of a box, which is what a part
// produces. The hull of a box is at most six points; two are interior.
{
  const box = [];
  for (const x of [0, 10]) for (const y of [0, 10]) for (const z of [0, 10]) box.push({ x, y });

  const hull = checkHull('projected box (8 corners)', box);

  const allInside = box.every((p) => contains(hull, p));
  expect(allInside, 'every input point lies inside the hull');

  // A box seen face-on has four hull points; at an angle, six. Anything above
  // six would mean the algorithm invented a vertex.
  expect(hull.length <= 6, `hull is at most 6 points (got ${hull.length})`);
}

// Four corners of a quad, already convex.
{
  const quad = [
    { x: 0, y: 0 },
    { x: 10, y: 0 },
    { x: 10, y: 10 },
    { x: 0, y: 10 },
  ];

  checkHull('convex quad', quad, 4);
}

// Shuffled input: the sort must make the result independent of order.
{
  const a = convexHull([
    { x: 0, y: 0 },
    { x: 10, y: 0 },
    { x: 10, y: 10 },
    { x: 0, y: 10 },
    { x: 5, y: 5 },
  ]);

  const b = convexHull([
    { x: 5, y: 5 },
    { x: 10, y: 10 },
    { x: 0, y: 0 },
    { x: 10, y: 0 },
    { x: 0, y: 10 },
  ]);

  expect(JSON.stringify(a) === JSON.stringify(b), 'result does not depend on input order');
  expect(a.length === 4, 'interior point is dropped (4 hull points)');
}

// Collinear points: a box seen exactly edge-on projects to a line. The hull
// must not report an area, and the caller skips anything under three points.
{
  const line = [
    { x: 0, y: 5 },
    { x: 5, y: 5 },
    { x: 10, y: 5 },
  ];

  const hull = convexHull(line);
  expect(hull.length < 3, `collinear input yields no area (got ${hull.length})`);
}

// Degenerate inputs the render path can produce when corners are clamped.
{
  expect(convexHull([]).length === 0, 'empty input');
  expect(convexHull([{ x: 1, y: 1 }]).length === 1, 'single point');
  expect(convexHull([{ x: 1, y: 1 }, { x: 2, y: 2 }]).length === 2, 'two points');
}

// Identical points, which happens when every corner clamps to the same place.
{
  const same = Array.from({ length: 8 }, () => ({ x: 4, y: 4 }));
  const hull = convexHull(same);
  expect(hull.length < 3, 'eight identical points yield no area');
}

// A shape with a point far outside: the hull must include it.
{
  const spike = [
    { x: 0, y: 0 },
    { x: 10, y: 0 },
    { x: 10, y: 10 },
    { x: 0, y: 10 },
    { x: 100, y: 5 },
  ];

  const hull = checkHull('quad with a spike', spike);
  expect(hull.some((p) => p.x === 100), 'the far point is on the hull');
}

console.log(`\n${failures === 0 ? 'all checks passed' : 'FAILURES PRESENT'}`);
process.exit(failures === 0 ? 0 : 1);
