import { describe, expect, test } from 'claude-code/testing'

import {
  HOLD_MS,
  MAX_BACKOFF_MS,
  backoffMs,
  forkEffort,
  isLinkEndpoint,
  isLinkToken,
  isOwnPrompt,
  pollUrl,
  readPollAnswer,
  submitContext,
} from '../hooks/link'

describe('the endpoint and the token', () => {
  test('only loopback http with a port is dialled', async () => {
    expect(isLinkEndpoint('http://127.0.0.1:52011')).toBe(true)
    expect(isLinkEndpoint('http://127.0.0.1:1')).toBe(true)
    expect(isLinkEndpoint('http://127.0.0.1:65535')).toBe(true)
    // Never another host, scheme, port or a path: the token goes nowhere but this machine's Agentmaster.
    expect(isLinkEndpoint('http://127.0.0.1:0')).toBe(false)
    expect(isLinkEndpoint('http://127.0.0.1:65536')).toBe(false)
    expect(isLinkEndpoint('https://127.0.0.1:52011')).toBe(false)
    expect(isLinkEndpoint('http://localhost:52011')).toBe(false)
    expect(isLinkEndpoint('http://example.com:80')).toBe(false)
    expect(isLinkEndpoint('http://127.0.0.1:52011/v1')).toBe(false)
    expect(isLinkEndpoint('http://127.0.0.1')).toBe(false)
    expect(isLinkEndpoint('')).toBe(false)
    expect(isLinkEndpoint(undefined)).toBe(false)
  })

  test('a token is 32 lowercase hex digits', async () => {
    expect(isLinkToken('0123456789abcdef0123456789abcdef')).toBe(true)
    expect(isLinkToken('0123456789ABCDEF0123456789abcdef')).toBe(false)
    expect(isLinkToken('0123456789abcdef0123456789abcde')).toBe(false)
    expect(isLinkToken('0123456789abcdef0123456789abcdef0')).toBe(false)
    expect(isLinkToken('')).toBe(false)
    expect(isLinkToken(undefined)).toBe(false)
  })
})

describe('the poll', () => {
  test('names the hold and the conversation, encoded', async () => {
    expect(pollUrl('http://127.0.0.1:5', 'a1b2-c3')).toBe(`http://127.0.0.1:5/v1/commands?hold=${HOLD_MS}&session=a1b2-c3`)
    expect(pollUrl('http://127.0.0.1:5', 'a b&c')).toBe(`http://127.0.0.1:5/v1/commands?hold=${HOLD_MS}&session=a%20b%26c`)
  })

  test('the answer gives its well-formed commands and the release', async () => {
    expect(readPollAnswer('{"commands":[{"id":"c1","kind":"fork","prompt":"why?"}]}')).toEqual({
      commands: [{ id: 'c1', kind: 'fork', prompt: 'why?' }],
      release: false,
    })
    expect(readPollAnswer('{"commands":[{"id":1,"kind":"fork"},{"kind":"fork"},"x",{"id":"c2","kind":"fork"}]}').commands).toEqual([
      { id: 'c2', kind: 'fork' },
    ])
    expect(readPollAnswer('{"commands":[],"release":true}')).toEqual({ commands: [], release: true })
    // Not JSON, not an object, no list: nothing to do (the next poll asks again).
    expect(readPollAnswer('not json')).toEqual({ commands: [], release: false })
    expect(readPollAnswer('null')).toEqual({ commands: [], release: false })
    expect(readPollAnswer('{"commands":"x"}')).toEqual({ commands: [], release: false })
  })
})

describe('the backoff and the effort', () => {
  test('doubles from a second up to its cap', async () => {
    expect(backoffMs(1)).toBe(1000)
    expect(backoffMs(2)).toBe(2000)
    expect(backoffMs(3)).toBe(4000)
    expect(backoffMs(6)).toBe(MAX_BACKOFF_MS)
    expect(backoffMs(50)).toBe(MAX_BACKOFF_MS)
    expect(backoffMs(0)).toBe(1000)
  })

  test('only the five levels reach the fork', async () => {
    expect(forkEffort('low')).toBe('low')
    expect(forkEffort('max')).toBe('max')
    expect(forkEffort('xhigh')).toBe('xhigh')
    expect(forkEffort('ultra')).toBe(undefined)
    expect(forkEffort('')).toBe(undefined)
    expect(forkEffort(undefined)).toBe(undefined)
  })
})

describe('the submit command', () => {
  test('keeps the context entries that are words, in order', async () => {
    expect(submitContext(['what stopped', '', '  ', 7, null, 'and why'])).toEqual(['what stopped', 'and why'])
    // Anything but a list attaches nothing (the prompt still goes).
    expect(submitContext(undefined)).toEqual([])
    expect(submitContext('a string')).toEqual([])
    expect(submitContext({ 0: 'x' })).toEqual([])
  })

  test('only the submission of this plugin gets the context', async () => {
    // The text itself, or the text as Claude Code frames a plugin's prompt for the model.
    expect(isOwnPrompt('Resume', 'Resume', 'agentmaster-link')).toBe(true)
    expect(isOwnPrompt(['The agentmaster-link plugin sent a message: Resume', '', '  This is how ...'].join('\n'), 'Resume', 'agentmaster-link')).toBe(true)
    // ...with the newline Claude Code 2.1.322 really writes after the colon (the live check of 2026-12-04).
    expect(isOwnPrompt(['The agentmaster-link plugin sent a message:', 'Resume', '', 'This is how ...'].join('\n'), 'Resume', 'agentmaster-link')).toBe(true)
    expect(isOwnPrompt(['The agentmaster-link plugin sent a message:', 'Resumed work'].join('\n'), 'Resume', 'agentmaster-link')).toBe(false)
    // Another text, another plugin's frame, no prompt, no pending text: never.
    expect(isOwnPrompt('Resume the build', 'Resume', 'agentmaster-link')).toBe(false)
    expect(isOwnPrompt('The prompt-queue plugin sent a message: Resume', 'Resume', 'agentmaster-link')).toBe(false)
    expect(isOwnPrompt(undefined, 'Resume', 'agentmaster-link')).toBe(false)
    expect(isOwnPrompt(7, 'Resume', 'agentmaster-link')).toBe(false)
    expect(isOwnPrompt('', '', 'agentmaster-link')).toBe(false)
  })
})
