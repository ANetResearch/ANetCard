// Number, size, time and identifier formats (zh-CN). A missing value is DASH; the caller says why (Value.tsx).
export const DASH = '—'

const nf = new Intl.NumberFormat('zh-CN')
export const int = (n: number | null | undefined): string => (n === null || n === undefined || !Number.isFinite(n) ? DASH : nf.format(Math.round(n)))

/** 0.0123 -> "1.2%" */
export function pct(part: number, whole: number, digits = 1): string {
  if (!whole) return DASH
  const v = (part / whole) * 100
  return `${v < 10 && v > 0 ? v.toFixed(digits) : Math.round(v)}%`
}

/** milliseconds: "86 ms", "1.24 s", "38 s" */
export function ms(v: number | null | undefined): string {
  if (v === null || v === undefined || !Number.isFinite(v)) return DASH
  if (v < 1000) return `${Math.round(v)} ms`
  if (v < 10000) return `${(v / 1000).toFixed(2)} s`
  return `${Math.round(v / 1000)} s`
}

/** bytes in binary units: "812 B", "4.2 MB" */
export function bytes(v: number | null | undefined): string {
  if (v === null || v === undefined || !Number.isFinite(v)) return DASH
  const units = ['B', 'KB', 'MB', 'GB', 'TB']
  let n = v
  let i = 0
  while (n >= 1024 && i < units.length - 1) {
    n /= 1024
    i++
  }
  return `${i === 0 ? Math.round(n) : n < 10 ? n.toFixed(1) : Math.round(n)} ${units[i]}`
}

/** seconds of uptime: "3 天 4 小时", "2 小时 5 分钟", "45 秒" */
export function duration(seconds: number): string {
  const s = Math.max(0, Math.floor(seconds))
  const d = Math.floor(s / 86400)
  const h = Math.floor((s % 86400) / 3600)
  const m = Math.floor((s % 3600) / 60)
  if (d > 0) return `${d} 天 ${h} 小时`
  if (h > 0) return `${h} 小时 ${m} 分钟`
  if (m > 0) return `${m} 分钟`
  return `${s} 秒`
}

/** "刚刚", "12 秒前", "5 分钟前", "3 小时前", "2 天前"; 0 or missing -> DASH */
export function ago(at: number | null | undefined, now = Date.now() / 1000): string {
  if (!at) return DASH
  const s = Math.max(0, Math.round(now - at))
  if (s < 5) return '刚刚'
  if (s < 60) return `${s} 秒前`
  if (s < 3600) return `${Math.floor(s / 60)} 分钟前`
  if (s < 86400) return `${Math.floor(s / 3600)} 小时前`
  return `${Math.floor(s / 86400)} 天前`
}

const pad = (n: number) => String(n).padStart(2, '0')
/** unix seconds -> "14:05" */
export const clock = (t: number): string => {
  const d = new Date(t * 1000)
  return `${pad(d.getHours())}:${pad(d.getMinutes())}`
}
/** unix seconds -> "14:05:32" */
export const clockS = (t: number): string => {
  const d = new Date(t * 1000)
  return `${pad(d.getHours())}:${pad(d.getMinutes())}:${pad(d.getSeconds())}`
}
/** unix seconds -> "12 月 6 日" */
export const day = (t: number): string => {
  const d = new Date(t * 1000)
  return `${d.getMonth() + 1} 月 ${d.getDate()} 日`
}
/** unix seconds -> "12/6" */
export const dayShort = (t: number): string => {
  const d = new Date(t * 1000)
  return `${d.getMonth() + 1}/${d.getDate()}`
}
/** unix seconds -> "12 月 6 日 14:05", or "今天 14:05" */
export function stamp(t: number | null | undefined): string {
  if (!t) return DASH
  const d = new Date(t * 1000)
  const today = new Date()
  const same = d.toDateString() === today.toDateString()
  return same ? `今天 ${clock(t)}` : `${day(t)} ${clock(t)}`
}

const sameDay = (a: Date, b: Date) => a.toDateString() === b.toDateString()
/** unix seconds -> "今天", "昨天", "12 月 6 日" */
export function dayLabel(t: number): string {
  const d = new Date(t * 1000)
  const today = new Date()
  if (sameDay(d, today)) return '今天'
  const y = new Date(today)
  y.setDate(today.getDate() - 1)
  if (sameDay(d, y)) return '昨天'
  return day(t)
}
/** a list time: "14:05" today, "昨天", "12 月 6 日" */
export function listTime(t: number | null | undefined): string {
  if (!t) return DASH
  const label = dayLabel(t)
  return label === '今天' ? clock(t) : label
}

/** audio length in milliseconds -> "0:04", "1:12" (`floor` for a running position) */
export function mmss(v: number, floor = false): string {
  const s = Math.max(0, floor ? Math.floor(v / 1000) : Math.round(v / 1000))
  return `${Math.floor(s / 60)}:${pad(s % 60)}`
}

/** "bafyreigd…qme5yje" */
export function shortAid(aid: string | null | undefined, head = 8, tail = 6): string {
  if (!aid) return DASH
  return aid.length <= head + tail + 1 ? aid : `${aid.slice(0, head)}…${aid.slice(-tail)}`
}

/** "sha256-3fa9…c21e" */
export function shortCid(cid: string): string {
  return cid.length > 24 ? `${cid.slice(0, 13)}…${cid.slice(-4)}` : cid
}

/** "482913" -> "482 913" */
export const code6 = (c: string): string => (c.length === 6 ? `${c.slice(0, 3)} ${c.slice(3)}` : c)

/** "02:41" */
export function countdown(seconds: number): string {
  const s = Math.max(0, Math.ceil(seconds))
  return `${pad(Math.floor(s / 60))}:${pad(s % 60)}`
}
