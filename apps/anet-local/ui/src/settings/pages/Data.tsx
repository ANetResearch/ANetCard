// 数据: what ANet Local keeps on this Mac. Sizes and the data folder, the personal memory (add, recall test, delete),
// and the recordings and attachments (delete).
import * as React from 'react'
import { errorText, post } from '@/api/client'
import { mutate, useQuery } from '@/api/store'
import type { MemoryItem, RecallItem, Recording, StorageInfo } from '@/api/types'
import { T, fill } from '@/text'
import { bytes, int, shortCid, stamp } from '@/lib/format'
import {
  AlertDialog, AlertDialogAction, AlertDialogCancel, AlertDialogContent, AlertDialogDescription, AlertDialogFooter,
  AlertDialogHeader, AlertDialogTitle,
} from '@/ui/components/ui/alert-dialog'
import { Badge } from '@/ui/components/ui/badge'
import { Button } from '@/ui/components/ui/button'
import { InputGroup, InputGroupAddon, InputGroupButton, InputGroupInput } from '@/ui/components/ui/input-group'
import { Spinner } from '@/ui/components/ui/spinner'
import { Table, TableBody, TableCell, TableHead, TableHeader, TableRow } from '@/ui/components/ui/table'
import { Textarea } from '@/ui/components/ui/textarea'
import { Tooltip, TooltipContent, TooltipTrigger } from '@/ui/components/ui/tooltip'
import { useAction, notify } from '@/ui/common/hooks'
import { PathRow, Section } from '@/ui/common/parts'
import { Icon } from '@/ui/icons'
import { staggerStyle, useStaggerReveal } from '@/ui/motion/motion'
import type { PageProps } from '../Settings'
import { EmptyState, Loaded, PageIntro, Readout, Readouts, ResultAlert } from '../shared'

const KIND: Record<string, string> = { note: '笔记', remind: '提醒', event: '事件', recording: '录音', attachment: '附件' }
const source = (s: string) => (s === 'app' ? '本机' : s.startsWith('bafy') ? 'ANet 用户' : `卡片 ${s}`)

export function DataPage(_: PageProps) {
  const q = useQuery<StorageInfo>('/api/storage', 5000)
  return (
    <>
      <PageIntro text={T['data.intro']} />
      <Loaded q={q}>
        {(s) => (
          <>
            <Section title="存储概况" description={T['data.local_desc']} flush>
              <Readouts bare>
                <Readout label="个人记忆" value={<span className="tnum">{int(s.memory.count)} 条</span>} sub={`${int(s.memory.chars)} 字`} />
                <Readout label="录音与附件" value={<span className="tnum">{bytes(s.blobs.bytes)}</span>} sub={`${int(s.blobs.count)} 个文件`} />
                <Readout label="数据库" value={<span className="tnum">{bytes(s.database)}</span>} sub="记忆、用量与设置" />
                <Readout label="本机模型" value={<span className="tnum">{bytes(s.models)}</span>} sub="MLX 模型文件" />
              </Readouts>
              <div className="flex min-h-12 items-center gap-4 border-t border-border px-5 py-2">
                <span className="w-16 shrink-0 text-hud-sub text-muted-foreground">数据目录</span>
                <PathRow path={s.path} />
              </div>
            </Section>
            <Memory items={s.items} count={s.memory.count} />
            <Recordings items={s.recordings} count={s.blobs.count} />
          </>
        )}
      </Loaded>
    </>
  )
}

function Memory({ items, count }: { items: MemoryItem[]; count: number }) {
  const [text, setText] = React.useState('')
  const [add, adding] = useAction(async () => {
    await mutate('/api/storage/memory', { text: text.trim() }, '/api/storage')
    setText('')
    notify('已保存到个人记忆')
  })
  const [query, setQuery] = React.useState('')
  const [recall, setRecall] = React.useState<{ pending: boolean; items: RecallItem[] | null; error: string | null }>({ pending: false, items: null, error: null })
  const search = async () => {
    if (!query.trim()) return
    setRecall({ pending: true, items: null, error: null })
    try {
      const r = await post<{ items: RecallItem[] }>('/api/storage/recall', { query: query.trim() })
      setRecall({ pending: false, items: r.items, error: null })
    } catch (e) {
      setRecall({ pending: false, items: null, error: errorText(e) })
    }
  }
  const [del, setDel] = React.useState<MemoryItem | null>(null)
  const list = React.useRef<HTMLDivElement>(null)
  useStaggerReveal(list, items.length > 0)
  return (
    <Section title="个人记忆" description={`${T['data.memory_desc']}共 ${int(count)} 条，此处显示最近 ${Math.min(items.length, 50)} 条。`} contentClassName="flex flex-col gap-5">
      <div className="grid grid-cols-2 gap-5">
        <div className="flex flex-col gap-1.5">
          <span className="cap">添加记忆</span>
          <Textarea value={text} onChange={(e) => setText(e.target.value)} rows={2} className="min-h-[60px] resize-none" placeholder="例如：每周六上午十点钢琴课" />
          <Button size="sm" className="self-start" disabled={!text.trim() || adding} onClick={() => void add()}>
            <Icon icon="add" data-icon="inline-start" />
            保存记忆
          </Button>
        </div>
        <div className="flex flex-col gap-1.5">
          <span className="cap">检索测试</span>
          <InputGroup>
            <InputGroupAddon>
              <Icon icon="search" />
            </InputGroupAddon>
            <InputGroupInput value={query} onChange={(e) => setQuery(e.target.value)} onKeyDown={(e) => e.key === 'Enter' && void search()} placeholder="输入问题，例如：出差住在哪里" />
            <InputGroupAddon align="inline-end">
              <InputGroupButton size="xs" disabled={!query.trim() || recall.pending} onClick={() => void search()}>
                {recall.pending ? <Spinner /> : null}
                检索
              </InputGroupButton>
            </InputGroupAddon>
          </InputGroup>
          {recall.error ? <ResultAlert ok={false} title="检索失败">{recall.error}</ResultAlert> : null}
          {recall.items ? (
            recall.items.length ? (
              <ol className="flex flex-col rounded-md bg-muted/60 px-2.5 py-1">
                {recall.items.slice(0, 4).map((it) => (
                  <li key={it.id} className="flex items-baseline gap-2.5 border-b border-border py-1.5 last:border-b-0">
                    <span className="num w-10 shrink-0 text-hud-sub text-muted-foreground">{it.score.toFixed(3)}</span>
                    <span className="line-clamp-1 text-ed-value">{it.text}</span>
                  </li>
                ))}
              </ol>
            ) : (
              <span className="text-hud-sub text-muted-foreground">没有相关记忆</span>
            )
          ) : null}
        </div>
      </div>
      {items.length === 0 ? (
        <EmptyState icon="svc.memory" title="尚无个人记忆" description={T['data.memory_empty_desc']} className="py-6" />
      ) : (
        <div ref={list} className="t-stagger -mb-1 flex flex-col border-t border-border">
          {items.map((m, i) => (
            <div key={m.id} className="t-stagger-line group flex items-start gap-3 border-b border-border py-2.5 last:border-b-0" style={staggerStyle(i)}>
              <Badge variant="outline" className="mt-0.5 w-10 shrink-0 font-normal">
                {KIND[m.kind] ?? m.kind}
              </Badge>
              <span className="flex min-w-0 flex-1 flex-col gap-0.5">
                <span className="text-ed-value leading-relaxed" data-selectable="">
                  {m.text}
                </span>
                <span className="text-hud-sub text-muted-foreground">
                  {source(m.source)} · {stamp(m.at)}
                </span>
              </span>
              <Tooltip>
                <TooltipTrigger render={<Button variant="ghost" size="icon-sm" className="opacity-60 group-hover:opacity-100" aria-label="删除这条记忆" onClick={() => setDel(m)} />}>
                  <Icon icon="remove" />
                </TooltipTrigger>
                <TooltipContent>删除</TooltipContent>
              </Tooltip>
            </div>
          ))}
        </div>
      )}
      <Confirm
        open={!!del}
        title="删除这条记忆"
        body={del ? fill(T['data.memory_delete'], { text: del.text.length > 40 ? `${del.text.slice(0, 40)}…` : del.text }) : ''}
        action="删除"
        onClose={() => setDel(null)}
        onConfirm={() => mutate(`/api/storage/memory/${del!.id}/delete`, {}, '/api/storage')}
      />
    </Section>
  )
}

function Recordings({ items, count }: { items: Recording[]; count: number }) {
  const [del, setDel] = React.useState<Recording | null>(null)
  return (
    <Section title="录音与附件" description={`${T['data.recordings_desc']}共 ${int(count)} 个，此处显示最近 ${Math.min(items.length, 50)} 个。`} flush={items.length > 0}>
      {items.length === 0 ? (
        <EmptyState icon="svc.recording" title="尚无录音与附件" description={T['data.recordings_empty_desc']} className="py-6" />
      ) : (
        <div data-lf-table="" className="px-5 pt-1 pb-2">
          <Table>
            <TableHeader>
              <TableRow>
                <TableHead className="h-8 px-0 text-[11px]">名称</TableHead>
                <TableHead className="h-8 text-[11px]">类型</TableHead>
                <TableHead className="h-8 text-[11px]" data-num="">大小</TableHead>
                <TableHead className="h-8 text-[11px]">来源</TableHead>
                <TableHead className="h-8 text-[11px]">时间</TableHead>
                <TableHead className="h-8 w-10 px-0 text-[11px]">
                  <span className="sr-only">操作</span>
                </TableHead>
              </TableRow>
            </TableHeader>
            <TableBody>
              {items.map((r) => (
                <TableRow key={r.cid}>
                  <TableCell className="max-w-56 px-0 py-2">
                    <span className="flex flex-col">
                      <span className="truncate text-ed-value">{r.name}</span>
                      <span className="num truncate text-[10px] leading-4 text-muted-foreground" title={r.cid}>
                        {shortCid(r.cid)}
                      </span>
                    </span>
                  </TableCell>
                  <TableCell className="py-2 text-ed-value">
                    {KIND[r.kind] ?? r.kind}
                    <span className="num ml-1.5 text-hud-sub text-muted-foreground">{r.mime}</span>
                  </TableCell>
                  <TableCell className="tnum py-2 text-ed-value" data-num="">
                    {bytes(r.size)}
                  </TableCell>
                  <TableCell className="py-2 text-ed-value">{source(r.source)}</TableCell>
                  <TableCell className="py-2 text-ed-value text-muted-foreground">{stamp(r.at)}</TableCell>
                  <TableCell className="px-0 py-1.5 text-right">
                    <Tooltip>
                      <TooltipTrigger render={<Button variant="ghost" size="icon-sm" aria-label={`删除 ${r.name}`} onClick={() => setDel(r)} />}>
                        <Icon icon="remove" />
                      </TooltipTrigger>
                      <TooltipContent>删除</TooltipContent>
                    </Tooltip>
                  </TableCell>
                </TableRow>
              ))}
            </TableBody>
          </Table>
        </div>
      )}
      <Confirm
        open={!!del}
        title={`删除 ${del?.name ?? ''}`}
        body={fill(T['data.blob_delete'], { size: del ? bytes(del.size) : '' })}
        action="删除"
        onClose={() => setDel(null)}
        onConfirm={() => mutate(`/api/storage/blobs/${del!.cid}/delete`, {}, '/api/storage')}
      />
    </Section>
  )
}

/** Destructive confirmation (the only place red is used). */
export function Confirm({ open, title, body, action, onClose, onConfirm }: { open: boolean; title: string; body: string; action: string; onClose: () => void; onConfirm: () => Promise<unknown> }) {
  const [run, pending] = useAction(async () => {
    await onConfirm()
    onClose()
  })
  return (
    <AlertDialog open={open} onOpenChange={(o) => !o && onClose()}>
      <AlertDialogContent>
        <AlertDialogHeader>
          <AlertDialogTitle>{title}</AlertDialogTitle>
          <AlertDialogDescription>{body}</AlertDialogDescription>
        </AlertDialogHeader>
        <AlertDialogFooter>
          <AlertDialogCancel>取消</AlertDialogCancel>
          <AlertDialogAction variant="destructive" disabled={pending} onClick={() => void run()}>
            {action}
          </AlertDialogAction>
        </AlertDialogFooter>
      </AlertDialogContent>
    </AlertDialog>
  )
}
