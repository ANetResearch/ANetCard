"""Generate varied utterances for distilling the local intent model.

The network's intent.classify labels them (anet-local-tool distill); the
categories here only make the set diverse. Deterministic (fixed seed).
Usage: python3 intent_corpus.py > utterances.txt
"""
import random

R = random.Random(20261206)

TIMES = ["明早八点", "今晚九点", "下午三点", "明天中午", "周五下班前", "下周一上午十点", "半小时后", "十分钟后", "后天早上",
         "今天六点半", "月底前", "周三晚上", "两小时后", "明天一早", "这周日", "下个月一号", "晚饭后", "睡前"]
TODOS = ["交报告", "给客户回电话", "取快递", "开周会", "给妈妈打电话", "交水电费", "吃药", "去健身房", "提交报销单", "预约体检",
         "买牛奶", "续签合同", "接孩子放学", "发周报", "检查服务器日志", "给车加油", "还图书馆的书", "准备演示材料"]
THINGS = ["车停在地下二层 B 区", "护照放在书房第二个抽屉", "WiFi 密码贴在路由器背面", "张总喜欢喝美式", "会议室改到了 702",
          "新门禁卡下周发", "项目代号叫北极星", "王经理的生日是十一月三日", "体检报告在邮箱里", "备用钥匙在门口地垫下",
          "客户要求周五前交付", "孩子的家长会在周四", "发票抬头用公司全称", "下次买的咖啡豆是耶加雪菲", "服务器到期时间是三月"]
TOPICS = ["量子计算", "通货膨胀", "光合作用", "区块链", "黑洞", "相对论", "机器学习", "地中海饮食", "冥想", "碳中和",
          "比特率", "蛋白质", "长城的历史", "人工智能伦理", "睡眠周期"]
PEOPLE = ["他", "她", "老王", "张总", "李老师", "客户", "妈妈", "小陈", "对方", "组长"]
REPLIES = ["好的，收到", "我晚点到", "今天来不及了，明天给你", "没问题", "可以，就按你说的办", "我在开会，稍后回电", "已经处理好了",
           "谢谢，辛苦了", "周五前给你答复", "这个方案我同意"]
APPS = ["音量调大一点", "音量调小", "静音", "亮度调高", "亮度调低一点", "打开蓝牙", "关闭提示音", "切换到下一页", "回到上一页",
        "开始录音", "停止录音", "停止播放", "重新播放刚才那段", "关闭振动", "打开振动", "电量还剩多少", "切换到夜间模式",
        "把字体调大", "重启一下", "进入配对模式", "连接到我的电脑", "断开网络", "清空草稿", "暂停", "继续播放"]
TASKS = ["帮我订一张明天去上海的高铁票", "帮我查一下下周北京的天气并整理成表格", "给我写一份季度销售总结", "帮我规划一个三天的杭州行程",
         "把这周的会议纪要整理后发给团队", "帮我比较三款笔记本电脑的价格", "帮我起草一封请假邮件", "帮我把这段话翻译成英文",
         "帮我在日历上安排和设计团队的评审会", "帮我查一下最近的快递到哪了", "帮我订周六晚上两个人的餐厅", "帮我把照片整理到相册里",
         "帮我做一个家庭月度预算表", "帮我搜集竞品的最新动态", "帮我写一段产品介绍文案", "帮我在电脑上打开昨天的设计稿",
         "帮我把会议录音转成文字并提炼要点", "帮我约张总下周二见面", "帮我生成一份项目周报", "帮我整理一下收件箱"]

def note():
    t = R.choice(THINGS)
    return R.choice([f"记一下，{t}", f"帮我记住{t}", f"备忘：{t}", f"记下来：{t}", f"{t}，先记着", f"随手记一下{t}",
                     f"灵感：可以把{R.choice(TOPICS)}讲给孩子听", f"刚才开会说{t}", f"记录一下今天跑了五公里", f"帮我记一笔，午饭花了三十八元",
                     f"把这个记下来：{t}"])

def remind():
    return R.choice([f"{R.choice(TIMES)}提醒我{R.choice(TODOS)}", f"提醒我{R.choice(TIMES)}{R.choice(TODOS)}",
                     f"{R.choice(TIMES)}叫我{R.choice(TODOS)}", f"别让我忘了{R.choice(TIMES)}{R.choice(TODOS)}",
                     f"设个提醒，{R.choice(TIMES)}{R.choice(TODOS)}", f"到{R.choice(TIMES)}的时候喊我{R.choice(TODOS)}",
                     f"记得{R.choice(TIMES)}提醒我一下{R.choice(TODOS)}", f"每天{R.choice(['早上七点', '晚上十点', '中午'])}提醒我{R.choice(['吃药', '喝水', '写日记', '锻炼'])}"])

def recall():
    t = R.choice(THINGS)
    q = R.choice(["我的车停在哪", "护照放哪了", "WiFi 密码是多少", "张总喜欢喝什么", "会议室改到哪了", "王经理生日是哪天",
                  "体检报告在哪", "备用钥匙放哪了", "客户要求什么时候交付", "家长会是哪天", "上次买的咖啡豆是什么",
                  "服务器什么时候到期", "项目代号是什么"])
    return R.choice([q, f"我之前说过{q.replace('是多少', '').replace('在哪', '')}吗", f"帮我想想{q}", f"我上次记的{q}",
                     f"你还记得{q}吗", f"昨天我说的那件事是什么来着", f"上周开会提到的截止日期是哪天", f"我之前记的那个电话号码是多少"])

def chat():
    topic = R.choice(TOPICS)
    return R.choice([f"什么是{topic}", f"给我讲讲{topic}", f"{topic}是怎么回事", f"你怎么看{topic}", f"用简单的话解释一下{topic}",
                     "今天天气怎么样", "讲个笑话吧", "你叫什么名字", "你觉得我该早睡吗", "推荐一本书", "人为什么会做梦",
                     "随便聊聊吧", "今天有点累", "周末适合做什么", "一加一等于几", f"{topic}和我们的生活有什么关系"])

def task():
    return R.choice(TASKS) + R.choice(["", "，尽快", "，谢谢", "，明天之前", "，越详细越好"])

def reply():
    p, r = R.choice(PEOPLE), R.choice(REPLIES)
    return R.choice([f"回复{p}说{r}", f"告诉{p}{r}", f"回{p}：{r}", f"帮我回个消息给{p}，{r}", f"跟{p}说一声{r}",
                     f"给{p}回一句{r}", f"回一下刚才那条消息，说{r}"])

def app():
    return R.choice(APPS)

KINDS = [note, remind, recall, chat, task, reply, app]
seen = set()
out = []
attempts = 0
while len(out) < 1050 and attempts < 40000:
    attempts += 1
    s = R.choice(KINDS)()
    if s not in seen:
        seen.add(s)
        out.append(s)
R.shuffle(out)
print("\n".join(out))
