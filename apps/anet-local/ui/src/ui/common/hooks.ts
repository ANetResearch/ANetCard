// Small hooks: a ticking clock, an action runner with pending state and error toast.
import * as React from 'react'
import { errorText } from '@/api/client'
import { toast } from '@/ui/components/ui/toast'

/** unix seconds, re-rendered every `ms` */
export function useNow(ms = 1000): number {
  const [now, setNow] = React.useState(() => Date.now() / 1000)
  React.useEffect(() => {
    const id = window.setInterval(() => setNow(Date.now() / 1000), ms)
    return () => window.clearInterval(id)
  }, [ms])
  return now
}

export function notifyError(e: unknown, title = '操作未完成') {
  toast.add({ type: 'error', title, description: errorText(e) })
}

export function notify(title: string, description?: string) {
  toast.add({ type: 'success', title, description })
}

/**
 * Runs an async action once at a time. Errors go to a toast unless `inline` is set, in which case the caller reads
 * `error`. Returns [run, pending, error].
 */
export function useAction<A extends unknown[], R>(
  fn: (...args: A) => Promise<R>,
  opts: { inline?: boolean; errorTitle?: string } = {},
): [(...args: A) => Promise<R | undefined>, boolean, string | null] {
  const [pending, setPending] = React.useState(false)
  const [error, setError] = React.useState<string | null>(null)
  const ref = React.useRef(fn)
  ref.current = fn
  const run = React.useCallback(
    async (...args: A) => {
      setPending(true)
      setError(null)
      try {
        return await ref.current(...args)
      } catch (e) {
        if (opts.inline) setError(errorText(e))
        else notifyError(e, opts.errorTitle)
        return undefined
      } finally {
        setPending(false)
      }
    },
    [opts.inline, opts.errorTitle],
  )
  return [run, pending, error]
}
