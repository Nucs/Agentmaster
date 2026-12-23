import type { EngineInterface, Register } from 'claude-code'

import {
  HOLD_MS,
  MAX_FAILURES,
  PROTOCOL,
  RESULT_ATTEMPTS,
  VERSION,
  backoffMs,
  forkEffort,
  isLinkEndpoint,
  isLinkToken,
  isOwnPrompt,
  pollUrl,
  readPollAnswer,
  submitContext,
  type LinkCommand,
} from './link'

/**
 * agentmaster-link: the session's end of Agentmaster's session link
 * (Agentmaster's MOD_LINK.md, its first slice).
 *
 * Agentmaster launches every Claude tab with AM_LINK (its loopback server,
 * `http://127.0.0.1:<port>`) and AM_LINK_TOKEN (a token for that launch).
 * When both are there, this mod says hello and then keeps one poll open,
 * held by Agentmaster for up to five seconds: the moment Agentmaster has
 * something for this session, the poll answers with it.
 *
 * The one command so far is `fork`: a side question (Telegram's /btw). The mod
 * runs it with `$.model.fork`, the call Claude Code's own /btw is built on:
 * the main thread's last request again with one more user message, every tool
 * denied, its tail never cached and nothing written to the transcript, so the
 * API serves the whole conversation from the prompt cache. The result goes
 * back to Agentmaster as it is.
 *
 * The second command is `submit`: Agentmaster's WAKE of a session whose
 * background work a restart stopped (its HOOKS.md "Background work a restart
 * stopped"). The mod submits the command's text with `$.prompt.submit` — a
 * turn of its own once the session is idle, read by the model as this
 * plugin's message, never as the user's words — and its
 * `classic.UserPromptSubmit` hook attaches the command's context to that one
 * submission as `additionalContext`, which the model reads as a
 * system-reminder and the user never sees.
 *
 * Without the two variables (a session Agentmaster did not launch) the mod
 * does nothing at all. It draws nothing, hooks no tool and no keystroke, and
 * touches the conversation only with a prompt Agentmaster asked it to submit.
 */

/** One poll loop per module instance (a second session.start must not start another). */
let running = false

/**
 * The context of this mod's own submissions in flight, each waiting for its
 * prompt's `classic.UserPromptSubmit` event: a `submit` command puts its entry
 * here before it calls `$.prompt.submit`, and the hook takes it off as the
 * submission passes (or the command takes it back when it never came by).
 */
const pending: { text: string; context: string[] }[] = []

/**
 * Hooks `session.start`: after the engine's own start (`next(e)`), it starts
 * the link's loop once, detached, and answers what the engine answered.
 *
 * And `classic.UserPromptSubmit`, for one thing only: the mod's own
 * submission gets the context its `submit` command carried, as
 * `additionalContext` beside what the settings hooks beneath answered. Every
 * other prompt gets the hooks' answer as it was (`next(e)`), and with no
 * submission pending it is not even compared.
 *
 * @param on the engine's hook registrar
 */
export const register: Register = on => {
  on('session.start', async ($, e, next) => {
    const started = await next(e)
    if (!running) {
      running = true
      // Detached: session.start is awaited before the first prompt, and the
      // loop lives as long as the session (MOD_LINK.md F4, F5).
      void linkLoop($).finally(() => {
        running = false
      })
    }
    return started
  })
  on('classic.UserPromptSubmit', async ($, e, next) => {
    const answered = await next(e)
    if (pending.length === 0) return answered
    const at = pending.findIndex(p => isOwnPrompt(e.prompt, p.text, $.plugin.name))
    const own = at < 0 ? undefined : pending.splice(at, 1)[0]
    if (own === undefined) return answered
    // After what the settings hooks beneath answered: the entries reach the
    // model in this order, each as its own system-reminder line.
    return { ...answered, additionalContext: [...(answered.additionalContext ?? []), ...own.context] }
  })
}

/**
 * The link's loop: hello, then one held poll after another, each command run
 * on its own so the polling (the link's heartbeat) never waits for a fork.
 * Ends for good on a 404 or a 409 (not Agentmaster's token, another
 * protocol), on Agentmaster's `release`, or after MAX_FAILURES failures in a
 * row.
 *
 * @param $ the engine interface of the hook that started it
 */
async function linkLoop($: EngineInterface): Promise<void> {
  const endpoint = await $.env.get('AM_LINK')
  const token = await $.env.get('AM_LINK_TOKEN')
  if (!isLinkEndpoint(endpoint) || !isLinkToken(token)) return
  const headers = { 'x-am-token': token, 'content-type': 'application/json' }
  let saidHello = false
  let failures = 0
  for (;;) {
    try {
      const session = await $.session.id()
      if (!saidHello) {
        const { version } = await $.session.version()
        const hello = await $.http.fetch(`${endpoint}/v1/hello`, {
          method: 'POST',
          headers,
          body: JSON.stringify({ protocol: PROTOCOL, mod: VERSION, claude: version, session }),
        })
        if (hello.status === 404 || hello.status === 409) return
        if (!hello.ok) throw new Error(`hello answered ${hello.status}`)
        saidHello = true
      }
      const poll = await $.http.fetch(pollUrl(endpoint, session), { headers: { 'x-am-token': token } })
      if (poll.status === 404) return
      if (!poll.ok) throw new Error(`poll answered ${poll.status}`)
      failures = 0
      const { commands, release } = readPollAnswer(poll.text)
      if (release) return
      for (const command of commands) void runCommand($, endpoint, headers, command)
    } catch {
      failures += 1
      if (failures >= MAX_FAILURES) return
      // Say hello again after a failure: Agentmaster then logs the link anew.
      saidHello = false
      try {
        await $.clock.sleep(backoffMs(failures))
      } catch {
        return // the module's environment is gone
      }
    }
  }
}

/**
 * Runs one command and posts its result. `fork` resolves to `$.model.fork`'s
 * own result, sent as it is (`isAnswered` and `text`, or `reason`, with
 * `usage` and `effort`). `submit` resolves once its prompt entered the
 * session (its turn started, or it waits behind the running one):
 * `{ isSubmitted: true }`, or `{ isSubmitted: false, reason: 'dropped', error }`
 * when a hook refused it. Anything that goes wrong becomes a result too, so
 * Agentmaster's wait always ends.
 *
 * @param $ the engine interface
 * @param endpoint Agentmaster's endpoint
 * @param headers the token and the content type
 * @param command the command
 */
async function runCommand(
  $: EngineInterface,
  endpoint: string,
  headers: Record<string, string>,
  command: LinkCommand,
): Promise<void> {
  const startedAt = Date.now()
  let result: Record<string, unknown>
  try {
    if (command.kind === 'fork' && typeof command.prompt === 'string' && command.prompt !== '') {
      const effort = forkEffort(command.effort)
      const forked = await $.model.fork(effort === undefined ? { prompt: command.prompt } : { prompt: command.prompt, effort })
      result = { ...forked }
    } else if (command.kind === 'submit' && typeof command.text === 'string' && command.text.trim() !== '') {
      result = await submitOwn($, command.text, submitContext(command.context))
    } else if (command.kind === 'submit') {
      result = { isSubmitted: false, reason: 'bad-command', error: 'a submit command needs a text' }
    } else {
      result = { isAnswered: false, reason: 'unknown-command', error: `no such command: ${command.kind}` }
    }
  } catch (error) {
    result = { isAnswered: false, reason: 'mod-error', error: error instanceof Error ? error.message : String(error) }
  }
  const body = JSON.stringify({ results: [{ ...result, id: command.id, ms: Date.now() - startedAt, holdMs: HOLD_MS }] })
  for (let attempt = 1; attempt <= RESULT_ATTEMPTS; attempt += 1) {
    try {
      const posted = await $.http.fetch(`${endpoint}/v1/results`, { method: 'POST', headers, body })
      if (posted.ok || posted.status === 404) return
    } catch {
      // A failed post is tried again; Agentmaster's wait ends on its own timeout otherwise.
    }
    try {
      await $.clock.sleep(1000 * attempt)
    } catch {
      return
    }
  }
}

/**
 * Submits `text` as this plugin's own prompt (`$.prompt.submit`: a turn of
 * its own once the session is idle, read by the model as "The
 * agentmaster-link plugin sent a message: …") with `context` attached by the
 * mod's `classic.UserPromptSubmit` hook. The entry waits in `pending` only while the
 * submission is on its way: whatever happens to it — entered, dropped by a
 * hook, thrown — the entry is gone afterwards, so a later typed prompt with
 * the same words can never pick it up.
 *
 * @param $ the engine interface
 * @param text the prompt's text (not empty)
 * @param context the hidden context (possibly none)
 * @returns `{ isSubmitted: true }`, or `{ isSubmitted: false, reason: 'dropped', error }`
 * @throws whatever `$.prompt.submit` throws (runCommand turns it into a `mod-error` result)
 */
async function submitOwn($: EngineInterface, text: string, context: string[]): Promise<Record<string, unknown>> {
  const entry = { text, context }
  if (context.length > 0) pending.push(entry)
  try {
    const submitted = await $.prompt.submit({ text })
    return submitted.drop === undefined ? { isSubmitted: true } : { isSubmitted: false, reason: 'dropped', error: submitted.drop }
  } finally {
    // Taken back if the hook never took it (the submission never came by it).
    const at = pending.indexOf(entry)
    if (at >= 0) pending.splice(at, 1)
  }
}
