// Motion tier (relay ui/motion/tier.ts): html[data-motion] = "full" | "reduced" | "off". Full unless the OS asks for
// reduced motion or the app setting ui.reduceMotion is on. "off" (no animation at all; content at its end state) when
// `?motion=off` or the app's injected motion asks for it (verification snapshots), and while the page is hidden: an
// occluded window does not run animations, and entrance-animated content must not wait for them. When the page shows
// again the tier returns, and entrance animations play then.
import { useSyncExternalStore } from 'react'

export type MotionTier = 'full' | 'reduced' | 'off'

const mq = typeof matchMedia === 'function' ? matchMedia('(prefers-reduced-motion: reduce)') : null
let forced: MotionTier | null = null
let setting = false
let current: MotionTier = 'full'
const listeners = new Set<() => void>()

function apply(): void {
  const hidden = typeof document !== 'undefined' && document.visibilityState === 'hidden'
  const next: MotionTier = forced ?? (hidden ? 'off' : mq?.matches || setting ? 'reduced' : 'full')
  if (next === current && document.documentElement.dataset.motion === next) return
  current = next
  document.documentElement.dataset.motion = next
  for (const l of listeners) l()
}

const parse = (v: unknown): MotionTier | null => (v === 'off' || v === 'reduced' || v === 'full' ? v : null)

export function initMotionTier(search: string): void {
  forced = parse(new URLSearchParams(search).get('motion')) ?? parse(window.__ANET_LOCAL__?.motion)
  mq?.addEventListener('change', apply)
  document.addEventListener('visibilitychange', apply)
  apply()
}

/** Forces a tier from the native side (verification snapshots); null returns to the automatic choice. */
export function forceMotionTier(t: unknown): void {
  forced = parse(t)
  apply()
}

/** The app setting ui.reduceMotion. */
export function setReduceMotionSetting(on: boolean): void {
  if (setting === on) return
  setting = on
  apply()
}

export function getMotionTier(): MotionTier {
  return current
}

export function useMotionTier(): MotionTier {
  return useSyncExternalStore(
    (l) => {
      listeners.add(l)
      return () => listeners.delete(l)
    },
    () => current,
    () => current,
  )
}
