---
name: tidy-my-memory
description: Goes through the memories on an ANet Card with its owner, joins what is double, renews what no longer holds and removes what is useless. Use when the owner asks to tidy, review or clean their memory, for example once a month.
---

# Tidy the memory

1. Call `context_list`.
2. Find: two memories that say the same; a memory a later one contradicts; an arrangement whose day has passed; a sentence nobody understands without its conversation; something that looks like a password, a number of a document or another person's secret.
3. Show the owner a short list, at most fifteen lines, each with its number (#id) and what you propose: join, renew, remove, keep. Do nothing yet.
4. Do only what the owner agrees to: `context_remember` with `id` renews, `context_forget` removes. When two are joined, keep the earliest day in the text and every reason.
5. Never remove a decision because it turned out wrong: renew it and write down what was learnt.
6. End with one sentence: how many are left and what changed.
