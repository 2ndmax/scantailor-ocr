import { execFileSync } from 'node:child_process';
import { setTimeout as sleep } from 'node:timers/promises';
import { pathToFileURL } from 'node:url';

// GitHub sets started_at even when a hosted runner never acquired the job.
function unassigned(job) {
  return !job.runner_id && !job.runner_name && !job.steps?.length;
}

export async function watch(runId, attempt, api, pause = sleep) {
  const runPath = `actions/runs/${runId}`;
  // Token-triggered reruns may not produce another workflow_run event.
  // Follow our own retries until all jobs have runners or the budget runs out.
  for (;;) {
    const run = api(runPath);
    if (run.run_attempt > attempt) return; // Someone else already retried.
    if (run.run_attempt < attempt) {
      await pause(30000);
      continue;
    }
    const { jobs } = api(`${runPath}/attempts/${attempt}/jobs`);
    if (run.status !== 'completed') {
      if (jobs.length === 2 && jobs.every(job => !unassigned(job))) return;
      await pause(30000);
      continue;
    }

    const missed = jobs.filter(job => {
      if (!unassigned(job) || !['cancelled', 'failure', 'timed_out'].includes(job.conclusion)) return false;
      const annotations = api(`check-runs/${job.id}/annotations`);
      return annotations.some(note => note.message.includes('The job was not acquired by Runner of type hosted'));
    });
    if (!missed.length) return;
    if (attempt >= 4) throw new Error(`Runner unavailable after ${attempt} attempts for run ${runId}`);

    // Both matrix entries can time out together. A whole-run retry is safe
    // only when every job missed its runner.
    if (missed.length > 1 && missed.length !== jobs.length) {
      throw new Error('Cannot retry this subset of jobs together');
    }
    const target = missed.length === 1 ? `actions/jobs/${missed[0].id}` : runPath;
    console.log(`Retrying ${missed.map(job => job.name).join(', ')} in run ${runId}`);
    api(`${target}/rerun`, 'POST');
    attempt++;
    await pause(30000);
  }
}

if (import.meta.url === pathToFileURL(process.argv[1]).href) {
  await watch(process.env.RUN_ID, Number(process.env.ATTEMPT), (path, method = 'GET') => {
    const endpoint = `repos/${process.env.GITHUB_REPOSITORY}/${path}`;
    const output = execFileSync('gh', ['api', '--method', method, endpoint], { encoding: 'utf8' });
    if (method === 'GET') return JSON.parse(output);
  });
}
