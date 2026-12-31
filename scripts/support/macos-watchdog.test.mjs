import assert from 'node:assert/strict';
import test from 'node:test';
import { watch } from './macos-watchdog.mjs';

const missed = { id: 11, runner_id: 0, steps: [], conclusion: 'cancelled' };
const built = { id: 12, runner_id: 123, conclusion: 'success' };
const timeout = 'The job was not acquired by Runner of type hosted even after multiple attempts';

async function simulate(states, message = timeout, attempt = 1) {
  const posts = [];
  let index = 0;
  function api(path, method) {
    const [run_attempt, status, jobs] = states[index];
    if (method === 'POST') {
      assert.equal(status, 'completed');
      posts.push(path);
    } else if (path === 'actions/runs/42') return { run_attempt, status };
    else if (path === `actions/runs/42/attempts/${run_attempt}/jobs`) return { jobs };
    else if (path.endsWith('/annotations')) return [{ message }];
    else assert.fail(path);
  }
  await watch(42, attempt, api, async () => { index++; });
  return posts;
}

test('waits for the sibling and preserves its result, including failure', async () => {
  for (const conclusion of ['success', 'failure']) {
    assert.deepEqual(await simulate([
      [1, 'in_progress', [missed, built]],
      [1, 'completed', [missed, { ...built, conclusion }]],
      [1, 'completed', [missed, built]],
      [2, 'in_progress', [built, built]],
    ]), ['actions/jobs/11/rerun']);
  }
});

test('both missed, then only one missed', async () => {
  assert.deepEqual(await simulate([
    [1, 'completed', [missed, { ...missed, id: 12, conclusion: 'failure' }]],
    [2, 'completed', [built, { ...missed, id: 13 }]],
    [3, 'completed', [built, built]],
  ]), ['actions/runs/42/rerun', 'actions/jobs/13/rerun']);
});

test('ignores manual cancellation, actual build failures and superseded attempts', async () => {
  assert.deepEqual(await simulate([[1, 'completed', [missed, built]]], 'Cancelled by user'), []);
  assert.deepEqual(await simulate([[1, 'completed', [
    { ...built, conclusion: 'failure' }, { ...missed, steps: [{}] },
  ]]]), []);
  assert.deepEqual(await simulate([[2, 'completed', [missed, built]]]), []);
});

test('stops after three retries', async () => {
  await assert.rejects(simulate([[4, 'completed', [missed, built]]], timeout, 4), /after 4 attempts/);
});
