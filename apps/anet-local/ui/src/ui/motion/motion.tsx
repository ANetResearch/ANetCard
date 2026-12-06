// ANet Local React adapters for the transitions.dev orchestration snippets used in motion.css (brief motion.tsx,
// type-checked). Each function keeps the snippet's timing reads (getComputedStyle(...).getPropertyValue("--...")) so
// durations stay in sync with motion.css, and keeps the documented reflow (void el.offsetHeight) between state flips.
import * as React from 'react'

const ms = (name: string, fallback: number): number => {
  const v = parseFloat(getComputedStyle(document.documentElement).getPropertyValue(name))
  return Number.isFinite(v) ? v : fallback
}

/** E1 popover open (05 Menu dropdown). api/native.ts turns `__anetVisible(true|false)` into an `anet:popover` event
 *  with detail "open" / "close". The page is shown at once on mount: the first `__anetVisible(true)` can arrive
 *  before this page has loaded, and a root left at opacity 0 would hide the whole panel. */
export function usePopoverMotion(ref: React.RefObject<HTMLElement | null>) {
  React.useEffect(() => {
    const el = ref.current
    if (!el) return
    let timer = 0
    el.classList.add('is-open')
    const onEvent = (e: Event) => {
      const kind = (e as CustomEvent<'open' | 'close'>).detail
      window.clearTimeout(timer)
      if (kind === 'open') {
        el.classList.remove('is-closing')
        void el.offsetHeight
        el.classList.add('is-open')
      } else {
        el.classList.remove('is-open')
        el.classList.add('is-closing')
        timer = window.setTimeout(() => el.classList.remove('is-closing'), ms('--dropdown-close-dur', 150))
      }
    }
    window.addEventListener('anet:popover', onEvent)
    return () => {
      window.removeEventListener('anet:popover', onEvent)
      window.clearTimeout(timer)
    }
  }, [ref])
}

/** E3 list items appearing (18 Texts reveal). Put className="t-stagger" on the list and "t-stagger-line" plus
 *  style={{ '--i': index }} on each row; call with the list key so a new list replays the entrance. */
export function useStaggerReveal(ref: React.RefObject<HTMLElement | null>, key: unknown) {
  React.useLayoutEffect(() => {
    const el = ref.current
    if (!el) return
    el.classList.remove('is-hiding', 'is-shown')
    void el.offsetHeight
    el.classList.add('is-shown')
  }, [ref, key])
}

/** `style` for one stagger row */
export const staggerStyle = (i: number): React.CSSProperties => ({ '--i': i }) as React.CSSProperties

/** E4 toggle (27 Toggle): spread onto the shadcn <Switch> so the keyframes never play at mount. */
export const switchInitProps = {
  onPointerDown: (e: React.PointerEvent<HTMLElement>) => e.currentTarget.setAttribute('data-init', ''),
  onKeyDown: (e: React.KeyboardEvent<HTMLElement>) => e.currentTarget.setAttribute('data-init', ''),
}

/** E5 number counting up (36 Number subtle change). Formats with zh-CN grouping unless `format` is given. */
export function SubtleNumber({ value, format, className }: { value: number; format?: (n: number) => string; className?: string }) {
  const ref = React.useRef<HTMLSpanElement>(null)
  const prev = React.useRef<number | null>(null)
  const fmtRef = React.useRef(format)
  fmtRef.current = format
  React.useLayoutEffect(() => {
    const el = ref.current
    if (!el) return
    const fmt = (n: number) => (fmtRef.current ? fmtRef.current(n) : n.toLocaleString('zh-CN'))
    const str = fmt(value)
    el.setAttribute('aria-label', str)
    const before = prev.current
    prev.current = value
    if (before === null || before === value) {
      el.textContent = str
      return
    }
    const old = fmt(before)
    const sameLength = old.length === str.length
    el.style.setProperty('--subtle-dir', value >= before ? '1' : '-1')
    el.classList.remove('is-animating')
    el.replaceChildren()
    ;[...str].forEach((ch, i) => {
      if (sameLength && old[i] === ch) {
        el.append(ch)
        return
      }
      const slot = document.createElement('span')
      slot.className = 't-subtle-slot'
      if (sameLength) {
        const o = document.createElement('span')
        o.className = 't-subtle-old'
        o.setAttribute('aria-hidden', 'true')
        o.textContent = old[i]
        slot.appendChild(o)
      }
      const n = document.createElement('span')
      n.className = 't-subtle-new'
      n.textContent = ch
      slot.appendChild(n)
      el.appendChild(slot)
    })
    void el.offsetHeight
    el.classList.add('is-animating')
  }, [value])
  return <span ref={ref} className={['t-subtle-number num', className].filter(Boolean).join(' ')} />
}

/** E6 status change (04 Text states swap): three-phase swap whenever `text` changes. The DOM text is owned by this
 *  component, not by React children, so React never writes to a node the swap has replaced. */
export function SwapText({ text, className }: { text: string; className?: string }) {
  const ref = React.useRef<HTMLSpanElement>(null)
  const shown = React.useRef<string | null>(null)
  React.useLayoutEffect(() => {
    const el = ref.current
    if (!el) return
    if (shown.current === null) {
      shown.current = text
      el.textContent = text
      return
    }
    if (shown.current === text) return
    shown.current = text
    el.classList.add('is-exit')
    const t = window.setTimeout(() => {
      el.textContent = text
      el.classList.remove('is-exit')
      el.classList.add('is-enter-start')
      void el.offsetHeight
      el.classList.remove('is-enter-start')
    }, ms('--text-swap-dur', 150))
    return () => {
      window.clearTimeout(t)
      el.textContent = text
      el.classList.remove('is-exit', 'is-enter-start')
    }
  }, [text])
  return <span ref={ref} className={['t-text-swap', className].filter(Boolean).join(' ')} role="status" />
}

/** E7 model starting (28 Thinking states). The line changes when the backend reports a new phase, not on a timer;
 *  `longest` sizes the box so it never resizes mid-swap. The line spans are created here, outside React's children. */
export function ThinkingStatus({ text, longest, className }: { text: string; longest: string; className?: string }) {
  const box = React.useRef<HTMLSpanElement>(null)
  const live = React.useRef<HTMLSpanElement | null>(null)
  React.useLayoutEffect(() => {
    const host = box.current
    if (!host) return
    const line = (t: string, cls: string) => {
      const s = document.createElement('span')
      s.className = cls
      s.textContent = t
      s.setAttribute('data-text', t)
      host.appendChild(s)
      return s
    }
    const leaving = live.current
    if (!leaving) {
      live.current = line(text, 't-think-text')
      return
    }
    if (leaving.textContent === text) return
    const swap = ms('--think-swap', 150)
    const gap = ms('--think-gap', 50)
    leaving.classList.add('is-exit')
    const next = line(text, 't-think-text is-enter-start')
    live.current = next
    const t1 = window.setTimeout(() => {
      void next.offsetWidth
      next.classList.remove('is-enter-start')
    }, gap)
    const t2 = window.setTimeout(() => leaving.remove(), swap + gap)
    return () => {
      window.clearTimeout(t1)
      window.clearTimeout(t2)
      leaving.remove()
      next.classList.remove('is-enter-start') // a newer phase arrived mid-swap
    }
  }, [text])
  React.useEffect(
    () => () => {
      live.current?.remove()
      live.current = null
    },
    [],
  )
  return (
    <span ref={box} className={['t-think', className].filter(Boolean).join(' ')} role="status" aria-label={text}>
      <span className="t-think-sizer" aria-hidden="true">
        {longest.length >= text.length ? longest : text}
      </span>
    </span>
  )
}
