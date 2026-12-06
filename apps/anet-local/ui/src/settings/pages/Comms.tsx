// 通讯: what the cards archive on this Mac (messages, task requests and their answers) and the contacts on each card,
// as three tabs of one page.
import { COMMS_TABS, type CommsTab } from '@/copy'
import { T } from '@/text'
import type { PageProps } from '../Settings'
import { PageIntro, Segmented } from '../shared'
import { ContactsBody } from './Contacts'
import { MessagesBody } from './Messages'
import { TasksBody } from './Tasks'

export function CommsPage({ go, tab, setTab }: PageProps) {
  const current: CommsTab = COMMS_TABS.some((t) => t.id === tab) ? (tab as CommsTab) : 'messages'
  return (
    <>
      <PageIntro text={T['comms.intro']}>
        <Segmented value={current} options={COMMS_TABS} onChange={setTab} label="通讯内容" />
      </PageIntro>
      {current === 'messages' ? <MessagesBody /> : current === 'tasks' ? <TasksBody /> : <ContactsBody go={go} />}
    </>
  )
}
