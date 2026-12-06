// 任务: the task requests (task.request) in the archive, newest first. Per task: direction, title and detail, the
// peer, card and time, the options (the chosen one marked), the deadline, and whether it has been answered.
import * as React from 'react'
import { useQuery } from '@/api/store'
import type { TaskItem } from '@/api/types'
import { DIRECTION, messageState } from '@/copy'
import { T } from '@/text'
import { clock, day, int, shortAid, stamp } from '@/lib/format'
import { cn } from '@/lib/utils'
import { Badge } from '@/ui/components/ui/badge'
import { Table, TableBody, TableCell, TableHead, TableHeader, TableRow } from '@/ui/components/ui/table'
import { ToggleGroup, ToggleGroupItem } from '@/ui/components/ui/toggle-group'
import { useNow } from '@/ui/common/hooks'
import { Section, Value } from '@/ui/common/parts'
import { StatusWord } from '@/ui/common/status'
import { Icon } from '@/ui/icons'
import { EmptyState, Loaded } from '../shared'
import { cardTitle } from './Contacts'

type Filter = 'all' | 'open' | 'answered'
const FILTERS: Array<{ value: Filter; label: string }> = [
  { value: 'all', label: '全部' },
  { value: 'open', label: '等待回答' },
  { value: 'answered', label: '已回答' },
]

export function TasksBody() {
  const q = useQuery<{ tasks: TaskItem[] }>('/api/tasks', 5000)
  const [filter, setFilter] = React.useState<Filter>('all')
  return (
    <Loaded q={q}>
      {({ tasks }) => {
        const open = tasks.filter((t) => !t.answer).length
        const shown = tasks.filter((t) => (filter === 'all' ? true : filter === 'open' ? !t.answer : !!t.answer))
        return (
          <Section
            title="任务请求"
            description={tasks.length ? `共 ${int(tasks.length)} 项，${open ? `${int(open)} 项等待回答` : '均已回答'}。` : undefined}
            action={
              tasks.length ? (
                <ToggleGroup
                  value={[filter]}
                  onValueChange={(v) => {
                    const next = v[0] as Filter | undefined
                    if (next) setFilter(next)
                  }}
                  variant="outline"
                  size="sm"
                  spacing={0}
                  aria-label="按状态筛选"
                >
                  {FILTERS.map((f) => (
                    <ToggleGroupItem key={f.value} value={f.value} className="px-2.5">
                      {f.label}
                    </ToggleGroupItem>
                  ))}
                </ToggleGroup>
              ) : null
            }
            flush={tasks.length > 0 && shown.length > 0}
          >
            {tasks.length === 0 ? (
              <EmptyState icon="nav.tasks" title={T['comms.tasks_empty_title']} description={T['comms.tasks_empty_desc']} />
            ) : shown.length === 0 ? (
              <EmptyState icon="nav.tasks" title={filter === 'open' ? '没有等待回答的任务' : '没有已回答的任务'} />
            ) : (
              <TaskTable tasks={shown} />
            )}
          </Section>
        )
      }}
    </Loaded>
  )
}

function TaskTable({ tasks }: { tasks: TaskItem[] }) {
  const now = useNow(30000)
  return (
    <div data-lf-table="" className="px-5 pt-1 pb-2">
      <Table className="table-fixed">
        <TableHeader>
          <TableRow>
            <TableHead className="h-9 px-0 text-[11px]">任务</TableHead>
            <TableHead className="h-8 w-[24%] text-[11px]">选项</TableHead>
            <TableHead className="h-8 w-[15%] text-[11px]">截止时间</TableHead>
            <TableHead className="h-8 w-[22%] pr-0 text-[11px]">状态</TableHead>
          </TableRow>
        </TableHeader>
        <TableBody>
          {tasks.map((t) => (
            <TaskRow key={`${t.card}\n${t.id}`} t={t} now={now} />
          ))}
        </TableBody>
      </Table>
    </div>
  )
}

function TaskRow({ t, now }: { t: TaskItem; now: number }) {
  const overdue = !t.answer && t.due !== null && t.due < now
  const sent = messageState(t.state)
  const answerText = t.answer ? t.answer.text || (t.answer.choice !== null ? t.options[t.answer.choice] : '') : ''
  return (
    <TableRow data-task={t.id} className="align-top">
      <TableCell className="px-0 py-2.5 align-top whitespace-normal">
        <span className="flex min-w-0 flex-col gap-1">
          <span className="flex min-w-0 items-center gap-1.5">
            <Badge variant="outline" className="h-[18px] shrink-0 px-1.5 text-hud-sub font-normal">
              {DIRECTION[t.dir]}
            </Badge>
            <span className="min-w-0 truncate text-ed-value font-[560]" title={t.title}>
              {t.title}
            </span>
          </span>
          {t.detail ? (
            <span className="text-hud-sub leading-relaxed text-muted-foreground" data-selectable="">
              {t.detail}
            </span>
          ) : null}
          <span className="flex min-w-0 flex-wrap items-center gap-x-1.5 text-hud-sub text-muted-foreground">
            <span className={cn('text-foreground/80', !t.peerName && 'num text-[11px]')} title={t.peer}>
              {t.peerName || shortAid(t.peer)}
            </span>
            <span aria-hidden="true">·</span>
            <span>{cardTitle({ id: t.card, name: t.cardName })}</span>
            <span aria-hidden="true">·</span>
            <span className="tnum">{stamp(t.at)}</span>
          </span>
        </span>
      </TableCell>
      <TableCell className="py-2.5 align-top whitespace-normal">
        {t.options.length ? (
          <span className="flex flex-wrap gap-1">
            {t.options.map((o, i) => {
              const chosen = t.answer?.choice === i
              return (
                <span
                  key={i}
                  className={cn(
                    'inline-flex max-w-full items-center gap-1 rounded-sm px-1.5 text-hud-sub ring-1',
                    chosen ? 'font-[560] text-foreground ring-foreground/40' : 'text-muted-foreground ring-foreground/15',
                  )}
                >
                  {chosen ? <Icon icon="check" className="size-3 shrink-0" /> : null}
                  <span className="truncate">{o}</span>
                </span>
              )
            })}
          </span>
        ) : (
          <span className="text-hud-sub text-muted-foreground">无预设选项</span>
        )}
      </TableCell>
      <TableCell className="py-2.5 align-top whitespace-normal">
        {t.due ? (
          <span className="flex flex-col text-ed-value">
            <span>{day(t.due)}</span>
            <span className="tnum text-muted-foreground">{clock(t.due)}</span>
            {overdue ? <span className="text-hud-sub text-muted-foreground">已逾期</span> : null}
          </span>
        ) : (
          <Value value={null} reason="任务未设置截止时间" />
        )}
      </TableCell>
      <TableCell className="py-2.5 pr-0 align-top whitespace-normal">
        {t.answer ? (
          <span className="flex min-w-0 flex-col gap-0.5">
            <StatusWord tone="on" word="已回答" />
            <span className="text-ed-value break-words" data-selectable="">
              {answerText || '—'}
            </span>
            <span className="text-hud-sub text-muted-foreground">
              {t.answer.dir === 'out' ? '本人' : '对方'} · {stamp(t.answer.at)}
            </span>
          </span>
        ) : t.dir === 'out' && sent.tone === 'error' ? (
          <StatusWord tone="error" word={sent.word} reason="对方没有收到这项任务" />
        ) : (
          <span className="flex flex-col gap-0.5">
            <StatusWord tone="busy" word="等待回答" />
            {t.dir === 'out' ? <span className="text-hud-sub text-muted-foreground">{sent.word}</span> : null}
          </span>
        )}
      </TableCell>
    </TableRow>
  )
}
