// Port of the ESP preview's camera and projection, so the geometry can be checked
// without building the overlay.
//
// Mirrors make_view() and the viewport scaling in preview.cpp. The preview is only
// useful if the synthetic character actually projects into the surface and stays
// the right way up, and both are easy to get wrong in a way that produces an empty
// window rather than an error.
//
// Run: node tools/preview_check.mjs

const DEG = Math.PI / 180;

// Mirrors make_view(). Returns a row-major 4x4 with the translation in m[3][*],
// matching the layout the project's matrix4 uses.
function makeView(yawDegrees, distance, cameraHeight) {
  const yaw = yawDegrees * DEG;
  const c = Math.cos(yaw);
  const s = Math.sin(yaw);

  const camX = s * distance;
  const camZ = -c * distance;
  const camY = cameraHeight;

  const m = [
    [c, 0, -s, 0],
    [0, 1, 0, 0],
    [s, 0, c, 0],
    [0, 0, 0, 1],
  ];

  m[3][0] = -(m[0][0] * camX + m[1][0] * camY + m[2][0] * camZ);
  m[3][1] = -(m[0][1] * camX + m[1][1] * camY + m[2][1] * camZ);
  m[3][2] = -(m[0][2] * camX + m[1][2] * camY + m[2][2] * camZ);

  return m;
}

// Transforms a world point by the view matrix. Row-major with the translation in
// the last row means the result is v * M.
function transform(m, v) {
  return {
    x: v.x * m[0][0] + v.y * m[1][0] + v.z * m[2][0] + m[3][0],
    y: v.x * m[0][1] + v.y * m[1][1] + v.z * m[2][1] + m[3][1],
    z: v.x * m[0][2] + v.y * m[1][2] + v.z * m[2][2] + m[3][2],
  };
}

const NEAR_W = 0.05;
const MAX_SCREEN_RATIO = 16.0;

// Mirrors world_to_screen_clamped: the perspective divisor is clamped rather than
// rejected, so a corner behind the near plane still contributes.
function worldToScreenClamped(m, v, dims) {
  const t = transform(m, v);
  let w = t.z;

  if (w < NEAR_W) w = NEAR_W;

  const ratio = dims.x / dims.y;
  const maxX = dims.x * MAX_SCREEN_RATIO;
  const maxY = maxX / ratio;

  const x = (t.x / w) * dims.y * 0.5 + dims.x * 0.5;
  const y = -(t.y / w) * dims.y * 0.5 + dims.y * 0.5;

  return { x: Math.min(Math.max(x, -maxX), maxX), y: Math.min(Math.max(y, -maxY), maxY), z: w };
}

// The skeleton, as the preview declares it.
const SKELETON = [
  { key: 'HumanoidRootPart', y: 2.0, z: 0.0, hx: 1.0, hy: 1.0, hz: 0.5 },
  { key: 'LowerTorso', y: 2.35, z: 0.0, hx: 1.0, hy: 0.35, hz: 0.5 },
  { key: 'UpperTorso', y: 3.05, z: 0.0, hx: 1.0, hy: 0.35, hz: 0.5 },
  { key: 'Head', y: 4.4, z: 0.0, hx: 0.5, hy: 0.5, hz: 0.5 },
  { key: 'LeftUpperArm', y: 3.1, z: 0.0, hx: 0.25, hy: 0.6, hz: 0.25 },
  { key: 'LeftFoot', y: 0.15, z: 0.2, hx: 0.3, hy: 0.15, hz: 0.45 },
  { key: 'RightFoot', y: 0.15, z: 0.2, hx: 0.3, hy: 0.15, hz: 0.45 },
];

function lateralOffset(key) {
  if (key.startsWith('Left')) return -0.85;
  if (key.startsWith('Right')) return 0.85;
  return 0;
}

// Mirrors project_part plus the loop that builds the union box.
function projectCharacter(yaw, distance, cameraHeight, zoom, surface) {
  const m = makeView(yaw, distance, cameraHeight);

  // Zoom multiplies the viewport. The projection scales the world offset by
  // dims.y, so a larger viewport spreads the same angle over more of the surface.
  const inner = { x: surface.x * zoom, y: surface.y * zoom };
  const dims = inner;

  let minX = Infinity;
  let minY = Infinity;
  let maxX = -Infinity;
  let maxY = -Infinity;
  let any = false;

  for (const part of SKELETON) {
    const cx = lateralOffset(part.key);
    const cy = part.y;
    const cz = part.z;

    for (const sx of [-1, 1]) {
      for (const sy of [-1, 1]) {
        for (const sz of [-1, 1]) {
          const corner = { x: cx + part.hx * sx, y: cy + part.hy * sy, z: cz + part.hz * sz };

          const s = worldToScreenClamped(m, corner, dims);
          any = true;

          minX = Math.min(minX, s.x);
          minY = Math.min(minY, s.y);
          maxX = Math.max(maxX, s.x);
          maxY = Math.max(maxY, s.y);
        }
      }
    }
  }

  // Brought into the child's own space by removing the crop offset: the enlarged
  // viewport is centred on the surface, so half the excess is cut from each side.
  const cropX = (surface.x - inner.x) * 0.5;
  const cropY = (surface.y - inner.y) * 0.5;

  return {
    any,
    box: {
      minX: minX - cropX,
      minY: minY - cropY,
      maxX: maxX - cropX,
      maxY: maxY - cropY,
    },
    dims,
  };
}

let failures = 0;

function expect(condition, what) {
  console.log(`  ${condition ? 'ok   ' : 'FAIL '} ${what}`);
  if (!condition) failures++;
}

const SURFACE = { x: 320, y: 380 };

console.log('projection at the default camera\n');

{
  const r = projectCharacter(0, 14, 2.5, 1, SURFACE);

  expect(r.any, 'the character projects at all');

  const w = r.box.maxX - r.box.minX;
  const h = r.box.maxY - r.box.minY;

  expect(w > 4 && h > 4, `the box has real size (${w.toFixed(1)} x ${h.toFixed(1)})`);
  expect(r.box.maxY > r.box.minY, 'min is above max, so the rectangle is not inverted');
}

console.log('\nthe character is centred and upright\n');

{
  const r = projectCharacter(0, 14, 2.5, 1, SURFACE);

  const centreX = (r.box.minX + r.box.maxX) * 0.5;
  const centreY = (r.box.minY + r.box.maxY) * 0.5;

  // At yaw 0 the camera looks straight at the character, so it must sit on the
  // horizontal centre of the surface.
  expect(Math.abs(centreX - SURFACE.x * 0.5) < 12, `horizontally centred (${centreX.toFixed(1)} vs ${(SURFACE.x * 0.5).toFixed(1)})`);

  // The camera is above the character's middle and looks along -z, so the head
  // projects higher on screen -- smaller y -- than the feet.
  const head = worldToScreenClamped(makeView(0, 14, 2.5), { x: 0, y: 4.4, z: 0 }, { x: SURFACE.x, y: SURFACE.y });
  const feet = worldToScreenClamped(makeView(0, 14, 2.5), { x: 0, y: 0.0, z: 0 }, { x: SURFACE.x, y: SURFACE.y });

  expect(head.y < feet.y, `the head is above the feet (${head.y.toFixed(1)} < ${feet.y.toFixed(1)})`);
  expect(centreY > 0 && centreY < SURFACE.y, 'the character is inside the surface vertically');
}

console.log('\nrotating the camera\n');

{
  // The character's silhouette narrows as it is seen from the side, so the box
  // must change with yaw. A camera that ignored the yaw would give a constant
  // width, which is the bug this checks for.
  const front = projectCharacter(0, 14, 2.5, 1, SURFACE);
  const side = projectCharacter(90, 14, 2.5, 1, SURFACE);

  const wFront = front.box.maxX - front.box.minX;
  const wSide = side.box.maxX - side.box.minX;

  expect(Math.abs(wFront - wSide) > 1.0, `the width changes with yaw (${wFront.toFixed(1)} vs ${wSide.toFixed(1)})`);

  // And it stays on screen at every angle.
  let worst = null;

  for (let yaw = -180; yaw <= 180; yaw += 15) {
    const r = projectCharacter(yaw, 14, 2.5, 1, SURFACE);
    const w = r.box.maxX - r.box.minX;

    if (!worst || w > worst.w) worst = { yaw, w };
  }

  expect(worst.w < SURFACE.x * 2, `no angle produces an absurd width (worst ${worst.w.toFixed(1)} at ${worst.yaw}deg)`);
}

console.log('\ndistance and zoom\n');

{
  const near = projectCharacter(0, 8, 2.5, 1, SURFACE);
  const far = projectCharacter(0, 30, 2.5, 1, SURFACE);

  const hNear = near.box.maxY - near.box.minY;
  const hFar = far.box.maxY - far.box.minY;

  // Closer must be larger. This is the property that makes the Distance control
  // read the way its label says.
  expect(hNear > hFar, `closer is larger (${hNear.toFixed(1)} vs ${hFar.toFixed(1)})`);

  const zoomed = projectCharacter(0, 14, 2.5, 2, SURFACE);
  const plain = projectCharacter(0, 14, 2.5, 1, SURFACE);

  const hZoomed = zoomed.box.maxY - zoomed.box.minY;
  const hPlain = plain.box.maxY - plain.box.minY;

  expect(Math.abs(hZoomed - hPlain * 2) < 1.0, `zoom scales the result (${hZoomed.toFixed(1)} vs ${(hPlain * 2).toFixed(1)})`);
}

console.log('\ndegenerate inputs\n');

{
  // A camera inside the character, and one far away. Neither may produce NaN or
  // an inverted rectangle, because the drawing code floors and subtracts these
  // values without checking.
  for (const distance of [0.5, 1, 100, 500]) {
    const r = projectCharacter(0, distance, 2.5, 1, SURFACE);

    const finite = Number.isFinite(r.box.minX) && Number.isFinite(r.box.minY) && Number.isFinite(r.box.maxX) && Number.isFinite(r.box.maxY);
    const ordered = r.box.maxX >= r.box.minX && r.box.maxY >= r.box.minY;

    expect(finite, `distance ${distance}: all corners finite`);
    expect(ordered, `distance ${distance}: rectangle not inverted`);
  }

  // A tiny surface must not divide by zero.
  const tiny = projectCharacter(0, 14, 2.5, 1, { x: 1, y: 1 });
  expect(Number.isFinite(tiny.box.minX), 'a one-pixel surface stays finite');
}

console.log(`\n${failures === 0 ? 'all checks passed' : 'FAILURES PRESENT'}`);
process.exit(failures === 0 ? 0 : 1);
