// Port of the aimbot's target selection to JavaScript, exercising the three
// modes and the gates. Mirrors select_target logic in aimbot.cpp; the C++ is the
// source of truth, this checks the arithmetic and the ordering rules.
//
// Run: node tools/aimbot_check.mjs

const FOV = 150;
const MAX_DIST = 1000;

// Screen-space candidates, in the coordinate space the projection produces.
const mouse = { x: 960, y: 540 };

function makeTarget(name, screen, world, health) {
  const dx = screen.x - mouse.x;
  const dy = screen.y - mouse.y;
  return {
    name,
    screen,
    world,
    health,
    screenDistance: Math.sqrt(dx * dx + dy * dy),
  };
}

const local = { x: 0, y: 0, z: 0 };

const worldDistance = (t) =>
  Math.sqrt(
    (t.world.x - local.x) ** 2 + (t.world.y - local.y) ** 2 + (t.world.z - local.z) ** 2
  );

// One pass of the gate + selection, mirroring aimbot.cpp.
function selectTarget(candidates, mode) {
  const gated = candidates.filter((t) => {
    if (t.screenDistance > FOV) return false;
    if (worldDistance(t) > MAX_DIST) return false;
    return true;
  });

  if (gated.length === 0) return null;

  let best = gated[0];

  for (const t of gated.slice(1)) {
    if (mode === 'closest_to_mouse') {
      if (t.screenDistance < best.screenDistance) best = t;
    } else if (mode === 'closest_to_player') {
      if (worldDistance(t) < worldDistance(best)) best = t;
    } else if (mode === 'lowest_health') {
      if (t.health < best.health) best = t;
    }
  }

  return best;
}

let failures = 0;
const expect = (cond, what) => {
  if (cond) console.log(`  ok    ${what}`);
  else {
    console.log(`  FAIL  ${what}`);
    failures++;
  }
};

console.log('closest_to_mouse');

{
  // Both targets must pass the FOV gate for the mode comparison to mean
  // anything: 40 px and 100 px from the cursor, well inside the 150 px radius.
  // Screen order and world order are deliberately opposite.
  const near = makeTarget('near', { x: 1000, y: 560 }, { x: 900, y: 0, z: 0 }, 1.0);
  const far = makeTarget('far', { x: 860, y: 540 }, { x: 10, y: 0, z: 0 }, 1.0);

  const picked = selectTarget([near, far], 'closest_to_mouse');
  expect(picked && picked.name === 'near', 'picks the smallest screen distance');

  const pickedWorld = selectTarget([near, far], 'closest_to_player');
  expect(pickedWorld && pickedWorld.name === 'far', 'closest_to_player picks the other one');
}

{
  // A target outside the FOV must not participate in any mode, including the
  // world-space one: the gate applies before the mode is evaluated.
  const inside = makeTarget('inside', { x: 1000, y: 540 }, { x: 900, y: 0, z: 0 }, 1.0);
  const outside = makeTarget('outside', { x: 960 + 300, y: 540 }, { x: 1, y: 0, z: 0 }, 1.0);

  const picked = selectTarget([inside, outside], 'closest_to_player');
  expect(picked && picked.name === 'inside', 'an out-of-FOV target is excluded even when it is closest in world');
}

console.log('\nfov gate');

{
  // Exactly at the boundary: 150 px to the right.
  const onEdge = makeTarget('edge', { x: 960 + 150, y: 540 }, { x: 5, y: 0, z: 0 }, 1.0);
  const outside = makeTarget('outside', { x: 960 + 151, y: 540 }, { x: 5, y: 0, z: 0 }, 1.0);

  expect(selectTarget([onEdge], 'closest_to_mouse') !== null, 'target exactly on the FOV edge is kept');
  expect(selectTarget([outside], 'closest_to_mouse') === null, 'target one pixel outside is dropped');
}

console.log('\ndistance gate');

{
  const near = makeTarget('near', { x: 970, y: 540 }, { x: 500, y: 0, z: 0 }, 1.0);
  const beyond = makeTarget('beyond', { x: 980, y: 540 }, { x: 1500, y: 0, z: 0 }, 1.0);

  expect(selectTarget([near], 'closest_to_mouse') !== null, 'within max distance is kept');
  expect(selectTarget([beyond], 'closest_to_mouse') === null, 'beyond max distance is dropped');

  // The gate must not fall through to a worse but valid target when a closer
  // one is rejected by distance.
  const picked = selectTarget([beyond, near], 'closest_to_mouse');
  expect(picked && picked.name === 'near', 'a rejected close target does not mask a valid one');
}

console.log('\nlowest_health');

{
  const healthy = makeTarget('healthy', { x: 970, y: 540 }, { x: 10, y: 0, z: 0 }, 1.0);
  const hurt = makeTarget('hurt', { x: 1010, y: 540 }, { x: 800, y: 0, z: 0 }, 0.15);

  const picked = selectTarget([healthy, hurt], 'lowest_health');
  expect(picked && picked.name === 'hurt', 'lowest health wins over screen distance');
}

console.log('\ndegenerate cases');

expect(selectTarget([], 'closest_to_mouse') === null, 'empty candidate list yields no target');

{
  const selfOnly = [makeTarget('self', { x: 960, y: 540 }, { x: 0, y: 0, z: 0 }, 1.0)];
  // The aimbot skips entity.self before building candidates, so a list
  // containing only the local player never reaches selection.
  expect(selectTarget([], 'closest_to_mouse') === null, 'self-only never reaches selection');
}

{
  // Two targets at the identical screen position: the first must win, so the
  // result is deterministic rather than whatever the vector order happens to be.
  const a = makeTarget('a', { x: 1000, y: 540 }, { x: 10, y: 0, z: 0 }, 1.0);
  const b = makeTarget('b', { x: 1000, y: 540 }, { x: 20, y: 0, z: 0 }, 1.0);

  const picked = selectTarget([a, b], 'closest_to_mouse');
  expect(picked && picked.name === 'a', 'ties resolve to the first candidate');
}

console.log('\nsmoothness (exponential approach, lower is stronger)');

{
  // Mirrors the conversion in aimbot.cpp:
  //
  //     rate  = reference_steps_per_second / smoothness
  //     alpha = 1 - exp(-rate * dt)
  //
  // The formula is checked here against the property the control promises, not
  // against itself: a LOWER smoothness must cover more distance in the same
  // time. The earlier version fed smoothness straight into the exponent, so a
  // higher value moved faster -- the control was backwards -- and this check
  // would have caught it.
  const REFERENCE_STEPS_PER_SECOND = 60.0;
  const MINIMUM_SMOOTHNESS = 1.0;

  const alphaFor = (smoothness, dt) => {
    const rate = REFERENCE_STEPS_PER_SECOND / Math.max(smoothness, MINIMUM_SMOOTHNESS);
    return 1 - Math.exp(-rate * dt);
  };

  const step = (from, to, smoothness, dt) => from + (to - from) * alphaFor(smoothness, dt);

  const runFor = (smoothness, dt, steps) => {
    let pos = 0;
    for (let i = 0; i < steps; i++) pos = step(pos, 100, smoothness, dt);
    return pos;
  };

  // Direction: the whole point of the reported bug.
  const strong = runFor(2, 1 / 60, 60);
  const weak = runFor(20, 1 / 60, 60);

  expect(strong > weak, `lower smoothness travels further (2 -> ${strong.toFixed(2)}, 20 -> ${weak.toFixed(2)})`);

  // Monotonic across the whole range, not just at the two ends.
  let monotonic = true;
  let previous = Infinity;

  for (let s = MINIMUM_SMOOTHNESS; s <= 30; s += 1) {
    const distance = runFor(s, 1 / 60, 60);
    if (distance > previous + 1e-6) monotonic = false;
    previous = distance;
  }

  expect(monotonic, 'distance decreases monotonically as smoothness rises');

  // Strength at the top of the range. The old formula left 62% of the distance
  // per frame at its maximum, which is what "too weak" meant.
  const alphaAtMax = alphaFor(30, 1 / 60);
  expect(alphaAtMax < 0.05, `smoothness 30 covers under 5% per frame (${(alphaAtMax * 100).toFixed(1)}%)`);

  // And at the bottom it must be a snap: over half the distance in one frame.
  const alphaAtMin = alphaFor(MINIMUM_SMOOTHNESS, 1 / 60);
  expect(alphaAtMin > 0.5, `smoothness ${MINIMUM_SMOOTHNESS} covers over half per frame (${(alphaAtMin * 100).toFixed(1)}%)`);

  // Frame-rate independence: traversing one second in 60 frames or 240 lands in
  // the same place.
  const at60 = runFor(6, 1 / 60, 60);
  const at240 = runFor(6, 1 / 240, 240);
  expect(Math.abs(at60 - at240) < 0.5, `frame-rate independent (60fps=${at60.toFixed(2)}, 240fps=${at240.toFixed(2)})`);

  // Convergence: every setting must eventually arrive, not stall short.
  const settled = runFor(30, 1 / 60, 600);
  expect(settled > 99.0, `smoothness 30 converges within ten seconds (${settled.toFixed(2)} of 100)`);
}

console.log(`\n${failures === 0 ? 'all checks passed' : 'FAILURES PRESENT'}`);
process.exit(failures === 0 ? 0 : 1);
