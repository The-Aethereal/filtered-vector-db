# Demo video script (v1.1)

An animated video is finished: see the top of the [README](../README.md). This script is for a second one that you record yourselves, with your own voices.

4 minutes 30, two speakers. **A** = search and filters, **B** = safety and speed. No slides: you show the live site, two pictures in the README
and one terminal. The quoted lines are about 520 words, a calm speaking pace. Change the words to your own, but keep the numbers.

| Time | Who | What | On screen |
|---|---|---|---|
| 0:00 | A | What it is | live site, first screen |
| 0:20 | A | Search, then narrow it | live site |
| 1:05 | A | The same question, four ways | live site, the comparison |
| 1:35 | A | Which way wins, and why | README, "The chart" and the table below it |
| 2:15 | B | How data survives a crash | README, "Durability guarantees" |
| 2:45 | B | Ten crashes, live | terminal |
| 3:20 | B | Power loss, and who tests the tests | terminal |
| 3:45 | B | What a user feels | live site |
| 4:10 | A, B | What we learned | live site, first screen |

## Before you record

1. Open two browser tabs: <https://filtered-vector-db-production.up.railway.app> and the repository's README. Zoom 125 %, notifications off.
2. In the site's tab, open "What is recorded about you" at the bottom, click **Delete them now** and reload, so the checklist starts at zero.
3. Build once, and hide your name and folders in the terminal:

   ```bash
   cd ~/work/filtered-vector-db
   cmake --preset release && cmake --build --preset release --target crash_harness powerloss_loop
   PS1='$ '; clear
   ```

4. Run both terminal commands below once. Then record each part twice and keep the better one.

## The script

### 0:00 What it is (A)

**Show:** the first screen of the site.

> Search engines look for your words. This site looks for your meaning. It searches almost ten thousand research papers, and it runs on a
> vector database that we built from scratch in C++: the search index, the filters, and the part that survives crashes.

### 0:20 Search, then narrow it (A)

**Do:** click the example **predicting floods and storms**. Pause on the first results.

> I describe an idea, and I get the closest papers, even if they use other words. Look at the green box: it found them in less than a millisecond, and it measured
> about eleven hundred papers instead of all nine thousand seven hundred.

**Do:** set **Topic** to Machine learning and **From** to 2020. Point at the green box again.

> Now I only want machine learning papers since 2020. This is the hard part of the project. Only 358 papers pass, and most neighbours on the map are now
> forbidden. So the database changed its plan by itself: it checked those 358 directly.

### 1:05 The same question, four ways (A)

**Do:** click **Compare all four ways**. Point at "Papers measured".

> There are four ways to combine a search with a filter, and here are all of them on the same question. All four find the right ten papers. But searching first and
> filtering afterwards needs about ten times as many measurements. No way is always the best, so a planner chooses for every question.

### 1:35 Which way wins, and why (A)

**Do:** switch to the README, section **The chart**, and zoom in on the **left** picture ("independent"). Point at the blue line, then the orange one, then the red one.

> This is the same on one million vectors. On the left, few vectors pass, and checking them all wins: the blue line. On the right, most pass, and searching first wins: orange. The planner, in red, stays close to
> the best, up to 152 times faster than checking everything.

**Do:** scroll to the table **Why strict in-graph filtering breaks**. Point at the row for 10 %.

> And this surprised us. If you only step on matching nodes, the graph falls into islands. With ten percent matching, recall drops to 0.59. Without filters
> we reach 0.9958, the same as the well-known library hnswlib with the same settings.

### 2:15 How data survives a crash (B)

**Do:** scroll to **Durability guarantees**.

> A database must not lose what it confirmed. So every change is first written to a log, and forced onto the disk. Only then do we say "done". After a crash,
> we load the last snapshot and replay the log. If forcing it to the disk fails, we stop, because after that nobody knows what is really stored.

### 2:45 Ten crashes, live (B)

**Do:** switch to the terminal and run this (about 8 seconds):

```bash
build/release/crash_harness --runs 10 --dim 16 --seed 1 --dir /tmp/crashdemo --max-ms 1500 --min-ms 50
```

> This starts the database, writes to it, and kills it at a random moment, ten times. After each kill it opens the database again and checks every
> confirmed write.

**Wait for** the last line with `violations=0` and `PASS`.

> Zero violations. In our full run we did this 520 times, with 114 thousand confirmed operations, and lost none.

### 3:20 Power loss, and who tests the tests (B)

**Do:** run this (about 5 seconds):

```bash
build/release/powerloss_loop --iters 1000 --dir /dev/shm/powerloss
```

> Killing a program is not the same as losing power. So this simulates two thousand power cuts that also throw away everything not yet forced to the disk. We have not cut the power of
> a real machine. And to test our tests, we broke 25 important lines on purpose. The tests caught all 25.

### 3:45 What a user feels (B)

**Do:** back to the site. Click another example, for instance **why traffic jams happen**.

> Our first version needed almost nine seconds for one question. The search was fast, but the program loaded everything again each time. Now it takes
> five milliseconds on our laptop. And we tested this live site with a thousand simulated visitors for ten minutes: sixty-three thousand requests, no errors.

### 4:10 What we learned (A, then B)

**Do:** scroll to the top of the site.

> **A:** I learned that the best algorithm depends on the question, so measure before you choose.
>
> **B:** And I learned that "saved" only means something if you have tried to break it. The site and all the code are open. Try it yourself.

## Where the numbers come from

| Said | Source |
|---|---|
| about 1,100 of 9,762; 358 pass; about 10 times | the site shows them while you speak (1,125, 358 and 3,731 measured on 29 December 2026) |
| 152 times, 0.59, 0.9958 | [README](../README.md), "The chart" and "Results and findings" |
| 520 crashes, 114,131 operations, none lost | [README](../README.md), "Durability guarantees" |
| 25 of 25 lines | [TEST_PURGE.md](TEST_PURGE.md) |
| 8.8 s, now 4.8 ms | [results/v1.1](../results/v1.1/README.md) |
| 1,000 visitors, 63,239 requests | [web/README.md](../web/README.md), "Load test" |

If the site shows other numbers on the day, say what the screen says.

## After recording

- Watch it once without sound: is every text readable? At least 1080p, terminal font 18 pt.
- Upload it so that it opens without asking for permission (YouTube "unlisted" works), test the link in a private window, and put it next to "Try it live" in the README.
- If something fails while recording, cut to your second take. If the site is down, show it from `./run_site.sh`.

[demo.gif](demo.gif) and [demo.mp4](demo.mp4) are a separate terminal recording without speech, made by `scripts/record_demo.py`.
