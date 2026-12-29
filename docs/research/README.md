# Research protocol

Use this for decisions where observations could change what we build.
A small, decisive counterexample is often better than a benchmark. For
routine questions answer in the session. Save a report only when requested,
using the next unused `NNN-topic.md` here. Never overwrite an earlier study.
An investigation does not authorize implementation or policy changes.

## Before the experiment

- **Decision:** who benefits, which [P rules](../principles.md) and
  [G checks](../goals.md) apply, and what decision is blocked?
- **Alternatives:** include the unchanged system and the cheapest plausible
  fix. State the competing explanations and one observable prediction each.
- **Decision rule:** define equivalent results, a counterexample, the
  acceptable cost and what would favor each alternative. Record unknown
  thresholds as unknown. Fix the time/data budget and stop condition first.

## Run and record

1. Record commit, uncommitted changes, OS/CPU, compiler and flags, fixture
   size/distribution, generator or seed, and exact commands. Use public or
   synthetic inputs. Keep disposable files outside the checkout.
2. Check outputs, counts, errors and exit statuses against a reference
   before timing. A mismatch ends a speed comparison; preserve the smallest
   reproducer. A faster program doing less work is not a speedup.
3. For performance, separate startup from throughput and cold from warm
   input. Use identical machines and workload settings. Repeat the unchanged
   baseline to estimate noise, then alternate A/B and B/A. Report raw samples
   or their location, median and spread, throughput units, and peak RSS for
   the measured process. Identify what the RSS measurement excludes.
4. Vary a factor likely to overturn the conclusion. Examples: number of
   distinct keys, line length, pipe versus file, or small versus large input.
   Explain the limiting resource, or say what remains uncertain.
5. Separate observations, interpretation and limitations. Record failed or
   unavailable checks. If normal variation could explain the effect, defer.
   Do not silently drop outliers, retune the goal or generalize one host.

## Short report template

- Question, P/G IDs and candidate decisions:
- Prior prediction, disconfirming result and stop rule:
- Revision, environment, commands and reproducible fixture:
- Correctness reference and result:
- Observations (include units, spread and countermetric):
- What changed our mind, what remains unmeasured:
- Adopt / reject / defer; suggested next check and approval needed:

A recommendation is not an ADR. If approved, encode reproducible findings
in a regression test or benchmark where feasible and link the report from
the relevant decision.
