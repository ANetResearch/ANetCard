// 联系人: the contacts on each paired card, from the card state documents. One section per card; a contact deleted
// here is removed on this Mac at once and leaves the card the next time the card synchronises.
import * as React from 'react'
import { mutate, useQuery } from '@/api/store'
import type { CardsInfo, Contact, ContactsCard, ContactsInfo, InboxPairResult } from '@/api/types'
import { T, fill } from '@/text'
import { int, stamp } from '@/lib/format'
import { Badge } from '@/ui/components/ui/badge'
import { Button } from '@/ui/components/ui/button'
import { Textarea } from '@/ui/components/ui/textarea'
import { Table, TableBody, TableCell, TableHead, TableHeader, TableRow } from '@/ui/components/ui/table'
import { Tooltip, TooltipContent, TooltipTrigger } from '@/ui/components/ui/tooltip'
import { notify, notifyError } from '@/ui/common/hooks'
import { Aid, Section } from '@/ui/common/parts'
import { StatusWord } from '@/ui/common/status'
import { Icon } from '@/ui/icons'
import { EmptyState, Loaded } from '../shared'
import { Confirm } from './Data'

export const cardTitle = (c: { id: string; name: string }) => c.name || `ANet Card ${c.id}`

export function ContactsBody({ go }: { go: (to: string) => void }) {
  const q = useQuery<ContactsInfo>('/api/contacts', 5000)
  const cards = useQuery<CardsInfo>('/api/cards', 5000)
  // the target outlives `open`, so the confirmation keeps its text while it closes
  const [del, setDel] = React.useState<{ card: ContactsCard; contact: Contact } | null>(null)
  const [open, setOpen] = React.useState(false)
  return (
    <>
      <Loaded q={q}>
        {(info) =>
          info.cards.length === 0 ? (
            <div className="panel">
              <EmptyState icon="device.card" title={T['cards.empty_title']} description={T['comms.contacts_no_cards']}>
                <Button variant="outline" size="sm" onClick={() => go('cards')}>
                  前往卡片
                </Button>
              </EmptyState>
            </div>
          ) : (
            <div className="flex flex-col gap-8">
              <p className="-mb-3 max-w-[72ch] text-hud-sub text-muted-foreground">{T['comms.contacts_desc']}</p>
              <AddAgent />
              {info.cards.map((c) => (
                <CardContacts
                  key={c.id}
                  card={c}
                  pending={!!cards.data?.cards.find((x) => x.id === c.id)?.pending}
                  onDelete={(contact) => {
                    setDel({ card: c, contact })
                    setOpen(true)
                  }}
                />
              ))}
            </div>
          )
        }
      </Loaded>
      <Confirm
        open={open && !!del}
        title={`删除联系人“${del?.contact.name || '未命名'}”`}
        body={del ? fill(T['comms.contacts_delete'], { card: cardTitle(del.card), name: del.contact.name || '未命名联系人' }) : ''}
        action="删除"
        onClose={() => setOpen(false)}
        onConfirm={async () => {
          const d = del!
          await mutate(`/api/contacts/${encodeURIComponent(d.card.id)}/delete`, { aid: d.contact.aid }, '/api/contacts')
          notify('已删除联系人', '卡片在下次同步时移除该联系人。')
        }}
      />
    </>
  )
}

// 添加智能体: joins an ANet Inbox (the node of the computer where agents run) for every card on this Mac that has
// an ANet identity. The Inbox shows the pairing text with `anet-inbox pair`; the code in it is proven, never sent.
function AddAgent() {
  const [text, setText] = React.useState('')
  const [busy, setBusy] = React.useState(false)
  const value = text.trim()
  const valid = value.startsWith('anet-inbox:1;')
  const submit = async () => {
    setBusy(true)
    try {
      const r = await mutate<InboxPairResult>('/api/inbox/pair', { text: value })
      notify('已添加智能体', `“${r.inbox.name}”已加入 ${int(r.cards.length)} 张卡片的联系人，卡片在下次同步时生效。`)
      setText('')
    } catch (e) {
      notifyError(e, '未能添加智能体')
    } finally {
      setBusy(false)
    }
  }
  return (
    <Section
      title="添加智能体"
      description="在运行智能体的电脑上执行 anet-inbox pair，将显示的配对文本粘贴到此处。配对后，该智能体成为本机各卡片的联系人，可向卡片发送通知和待确认请求。"
    >
      <div className="flex flex-col gap-3">
        <Textarea
          value={text}
          onChange={(e) => setText(e.target.value)}
          placeholder="anet-inbox:1;aid=…;code=…;name=…;exp=…"
          rows={2}
          spellCheck={false}
          className="num text-ed-value"
          aria-label="配对文本"
        />
        <div className="flex items-center justify-end gap-3">
          {value && !valid ? <span className="text-hud-sub text-muted-foreground">配对文本以 anet-inbox:1 开头</span> : null}
          <Button size="sm" disabled={!valid || busy} onClick={submit}>
            {busy ? '正在添加' : '添加'}
          </Button>
        </div>
      </div>
    </Section>
  )
}

function CardContacts({ card, pending, onDelete }: { card: ContactsCard; pending: boolean; onDelete: (c: Contact) => void }) {
  const n = card.contacts.length
  return (
    <Section
      title={
        <span className="flex items-baseline gap-2">
          {cardTitle(card)}
          {card.name ? <span className="num text-hud-sub font-normal text-muted-foreground">{card.id}</span> : null}
        </span>
      }
      description={`${card.displayName ? `卡片显示名“${card.displayName}”，` : ''}共 ${int(n)} 位联系人。`}
      action={pending ? <StatusWord tone="busy" word="有修改等待卡片同步" /> : null}
      flush={n > 0}
    >
      {n === 0 ? (
        <EmptyState icon="nav.contacts" title="尚无联系人" description={T['comms.contacts_empty_desc']} className="py-6" />
      ) : (
        <div data-lf-table="" className="px-5 pt-1 pb-2">
          <Table className="table-fixed">
            <TableHeader>
              <TableRow>
                <TableHead className="h-9 px-0 text-[11px]">名称</TableHead>
                <TableHead className="h-8 w-[38%] text-[11px]">AID</TableHead>
                <TableHead className="h-8 w-[16%] text-[11px]">卡片编号</TableHead>
                <TableHead className="h-8 w-[22%] text-[11px]">添加时间</TableHead>
                <TableHead className="h-8 w-8 px-0 text-[11px]">
                  <span className="sr-only">操作</span>
                </TableHead>
              </TableRow>
            </TableHeader>
            <TableBody>
              {card.contacts.map((c) => (
                <TableRow key={c.aid} data-contact={c.aid}>
                  <TableCell className="truncate px-0 py-2 text-ed-value">
                    {c.name || <span className="text-muted-foreground">未命名</span>}
                    {c.role === 'agent' ? (
                      <Badge variant="outline" className="ml-2 align-middle">
                        智能体
                      </Badge>
                    ) : null}
                  </TableCell>
                  <TableCell className="py-1.5">
                    <Aid aid={c.aid} reason="卡片未提供对方的 AID" className="max-w-full" />
                  </TableCell>
                  <TableCell className="num py-2 text-ed-value">{c.card || <span className="font-sans text-muted-foreground">未提供</span>}</TableCell>
                  <TableCell className="truncate py-2 text-ed-value text-muted-foreground">{stamp(c.added)}</TableCell>
                  <TableCell className="px-0 py-1.5 text-right">
                    <Tooltip>
                      <TooltipTrigger render={<Button variant="ghost" size="icon-sm" aria-label={`删除联系人 ${c.name || c.aid}`} onClick={() => onDelete(c)} />}>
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
    </Section>
  )
}
