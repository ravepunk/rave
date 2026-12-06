// Port of the health and team filters, so their behaviour can be checked without
// building the overlay.
//
// The team rule is the one that is easy to get wrong. A server that exposes no
// Team instance is treated as a single side: every player resolves to the same
// team id, so the filter counts everybody as friendly. That is the intended
// behaviour, and it has a consequence worth testing explicitly -- with the filter
// on, a free-for-all server yields no target at all.
//
// Run: node tools/filter_check.mjs

// Mirrors the resolution in entities.cpp.
//
// `serverIsTeamless` is true when the Players service holds no Team instance.
// Zero means "not resolved" and is distinct from the shared id for a teamless
// server, so an unreadable Player is never silently counted as a teammate.
const TEAMLESS_SERVER_ID = 1;

function resolveTeam(serverIsTeamless, playerTeamAddress) {
  if (serverIsTeamless) return { teamId: TEAMLESS_SERVER_ID, resolved: true };
  if (playerTeamAddress) return { teamId: playerTeamAddress, resolved: true };
  return { teamId: 0, resolved: false };
}

// Mirrors the guard in both call sites: aimbot.cpp and visuals.cpp.
function shouldSkip(entity, options) {
  if (options.ignoreDead && entity.healthValid && entity.dead) return true;
  if (options.teamCheck && entity.teammate) return true;
  return false;
}

let failures = 0;

function expect(condition, what) {
  console.log(`  ${condition ? 'ok   ' : 'FAIL '} ${what}`);
  if (!condition) failures++;
}

console.log('health filter\n');

{
  const on = { ignoreDead: true, teamCheck: false };

  expect(shouldSkip({ healthValid: true, dead: false, teammate: false }, on) === false, 'a live entity is kept');
  expect(shouldSkip({ healthValid: true, dead: true, teammate: false }, on) === true, 'a dead entity is skipped');

  // The case that matters. A failed read leaves healthValid false, and the entity
  // must remain a valid target rather than being treated as dead.
  expect(shouldSkip({ healthValid: false, dead: false, teammate: false }, on) === false, 'an entity with unreadable health is kept');
  expect(shouldSkip({ healthValid: true, dead: true, teammate: false }, { ignoreDead: false, teamCheck: false }) === false, 'with the filter off a dead entity is kept');
}

console.log('\nteam resolution\n');

{
  // A free-for-all server: no Team instance, and the Player's Team member reads
  // zero.
  const ffa = resolveTeam(true, 0);
  expect(ffa.resolved === true, 'a teamless server still resolves a team');
  expect(ffa.teamId === TEAMLESS_SERVER_ID, 'and it is the shared id');

  // A server with teams.
  const red = resolveTeam(false, 0xAAAA);
  const blue = resolveTeam(false, 0xBBBB);
  expect(red.teamId === 0xAAAA, 'a team server reports the Team address');
  expect(red.teamId !== blue.teamId, 'two teams differ');

  // A team server where the Player's Team could not be read.
  const unknown = resolveTeam(false, 0);
  expect(unknown.resolved === false, 'an unreadable Team does not resolve');
  expect(unknown.teamId === 0, 'and its id is zero, not the shared id');

  // The distinction that matters: an unresolved player must not compare equal to
  // a teamless server's shared id.
  expect(unknown.teamId !== TEAMLESS_SERVER_ID, 'unresolved is distinct from the shared id');
}

console.log('\nfree-for-all with the team filter on\n');

{
  // Every player on one side. This is the reported situation.
  const entities = Array.from({ length: 8 }, () => ({
    healthValid: true,
    dead: false,
    teammate: true,
  }));

  const on = { ignoreDead: true, teamCheck: true };

  const kept = entities.filter((e) => !shouldSkip(e, on)).length;
  expect(kept === 0, `no target remains (${kept} of ${entities.length} kept)`);

  // With the filter off they are all targets again.
  const off = { ignoreDead: true, teamCheck: false };
  const keptOff = entities.filter((e) => !shouldSkip(e, off)).length;
  expect(keptOff === entities.length, `all ${entities.length} return with the filter off`);
}

console.log('\nserver with two teams\n');

{
  const red = resolveTeam(false, 0xAAAA);
  const blue = resolveTeam(false, 0xBBBB);

  // Local player on red; two teammates, two enemies.
  const entities = [
    { name: 'red-1', team: red, teammate: true, healthValid: true, dead: false },
    { name: 'red-2', team: red, teammate: true, healthValid: true, dead: false },
    { name: 'red-dead', team: red, teammate: true, healthValid: true, dead: true },
    { name: 'blue-1', team: blue, teammate: false, healthValid: true, dead: false },
    { name: 'blue-2', team: blue, teammate: false, healthValid: true, dead: false },
    { name: 'unknown', team: resolveTeam(false, 0), teammate: false, healthValid: true, dead: false },
  ];

  const on = { ignoreDead: true, teamCheck: true };
  const kept = entities.filter((e) => !shouldSkip(e, on)).map((e) => e.name);

  expect(kept.length === 3, `three targets remain (${kept.join(', ')})`);
  expect(kept.includes('blue-1') && kept.includes('blue-2'), 'both enemies are targets');
  expect(!kept.includes('red-1') && !kept.includes('red-2'), 'neither teammate is a target');
  expect(!kept.includes('red-dead'), 'the dead teammate is skipped');
  expect(kept.includes('unknown'), 'the player with no resolved team is still a target');
}

console.log('\nteam count\n');

{
  // Mirrors menu::team_count(), which counts distinct resolved ids.
  const count = (ids) => new Set(ids.filter((id) => id !== 0)).size;

  const ffa = [1, 1, 1, 1, 1];
  expect(count(ffa) === 1, `a free-for-all reports one side`);

  const two = [0xAAAA, 0xAAAA, 0xBBBB, 0xBBBB, 0xBBBB];
  expect(count(two) === 2, 'a two-team server reports two sides');

  // An unresolved player contributes nothing rather than inventing a side.
  const withUnknown = [0xAAAA, 0xBBBB, 0, 0];
  expect(count(withUnknown) === 2, 'unresolved players do not add a side');

  const none = [];
  expect(count(none) === 0, 'an empty snapshot reports nothing');
}

console.log(`\n${failures === 0 ? 'all checks passed' : 'FAILURES PRESENT'}`);
process.exit(failures === 0 ? 0 : 1);
