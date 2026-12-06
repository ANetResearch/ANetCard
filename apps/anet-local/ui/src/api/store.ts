// A small query cache shared by both surfaces. Each GET path has one entry; components subscribe with useQuery.
// Refreshes: window.__anetChanged() (the engine changed something) refetches every watched path at once; while the
// page is visible (window.__anetVisible) watched paths are polled, by default every 2 s. Mutations refetch after.
import * as React from 'react'
import { ApiError, get, request } from './client'

interface Entry {
  data: unknown
  error: ApiError | null
  loading: boolean
  fetchedAt: number
  inflight: Promise<void> | null
  watchers: Map<number, number> // watcher id -> poll interval (ms), 0 = never
  listeners: Set<() => void>
  snap: Snapshot<unknown>
}

export interface Snapshot<T> {
  data: T | undefined
  error: ApiError | null
  loading: boolean
}

const entries = new Map<string, Entry>()
let visible = typeof document === 'undefined' ? true : document.visibilityState !== 'hidden'
let nextWatcher = 1
const EMPTY: Snapshot<never> = { data: undefined, error: null, loading: true }

function entry(path: string): Entry {
  let e = entries.get(path)
  if (!e) {
    e = { data: undefined, error: null, loading: true, fetchedAt: 0, inflight: null, watchers: new Map(), listeners: new Set(), snap: EMPTY }
    entries.set(path, e)
  }
  return e
}

function publish(e: Entry) {
  e.snap = { data: e.data, error: e.error, loading: e.loading }
  for (const l of e.listeners) l()
}

export function fetchPath(path: string): Promise<void> {
  const e = entry(path)
  if (e.inflight) return e.inflight
  e.inflight = get<unknown>(path)
    .then((data) => {
      e.data = data
      e.error = null
    })
    .catch((err: unknown) => {
      e.error = err instanceof ApiError ? err : new ApiError(0, 'error', String(err))
    })
    .finally(() => {
      e.loading = false
      e.fetchedAt = Date.now()
      e.inflight = null
      publish(e)
    })
  return e.inflight
}

/** Puts a value the server returned (a mutation answer of the same shape) into the cache. */
export function prime(path: string, data: unknown) {
  const e = entry(path)
  e.data = data
  e.error = null
  e.loading = false
  e.fetchedAt = Date.now()
  publish(e)
}

/** Refetches every path that a mounted component watches. */
export function refreshAll() {
  for (const [path, e] of entries) if (e.watchers.size > 0) void fetchPath(path)
}

export function setVisible(v: boolean) {
  visible = v
  if (v) refreshAll()
}

// one ticker serves every watched path; nothing runs while the page is hidden
if (typeof window !== 'undefined') {
  window.setInterval(() => {
    if (!visible) return
    const now = Date.now()
    for (const [path, e] of entries) {
      if (e.watchers.size === 0 || e.inflight) continue
      const intervals = [...e.watchers.values()].filter((v) => v > 0)
      if (intervals.length === 0) continue
      if (now - e.fetchedAt >= Math.min(...intervals)) void fetchPath(path)
    }
  }, 500)
}

/** Watches a GET path. `poll` in ms (default 2000; 0 = only on change notices and mutations). */
export function useQuery<T>(path: string | null, poll = 2000): Snapshot<T> & { refetch: () => Promise<void> } {
  const [id] = React.useState(() => nextWatcher++)
  React.useEffect(() => {
    if (!path) return
    const e = entry(path)
    e.watchers.set(id, poll)
    if (!e.inflight && (e.fetchedAt === 0 || Date.now() - e.fetchedAt > 500)) void fetchPath(path)
    return () => {
      e.watchers.delete(id)
    }
  }, [path, poll, id])
  const snap = React.useSyncExternalStore(
    (l) => {
      if (!path) return () => {}
      const e = entry(path)
      e.listeners.add(l)
      return () => e.listeners.delete(l)
    },
    () => (path ? (entry(path).snap as Snapshot<T>) : (EMPTY as Snapshot<T>)),
  )
  const refetch = React.useCallback(() => (path ? fetchPath(path) : Promise.resolve()), [path])
  return { ...snap, refetch }
}

/** POST, then refresh what is watched. `into` primes a cached GET path with the answer when it has the same shape. */
export async function mutate<T>(path: string, body: unknown = {}, into?: string): Promise<T> {
  const data = await request<T>('POST', path, body)
  if (into) prime(into, data)
  refreshAll()
  return data
}
