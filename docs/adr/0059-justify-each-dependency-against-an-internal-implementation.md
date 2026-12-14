# 0059 — Justify each dependency against an internal implementation

- **Status:** Accepted
- **Date:** 2026-12-14
- **Deciders:** @LuisAhumadaMartens
- **Definition issue:** #1324

## Context

[ADR-0014](0014-dependency-and-licensing-policy.md) decides which licences a dependency may carry and how it is
reviewed, but not whether Lux should take the dependency at all. Each dependency adds supply-chain exposure, update
work and security alerts. Accepted ADRs are immutable, so this rule is a new decision that sits beside ADR-0014.

## Decision drivers

- Accept no known security risk.
- Keep the dependency graph small enough to review.
- Do not rewrite what a large, active upstream does better.

## Considered options

1. **Licence review only:** keep ADR-0014 as the only gate.
2. **Justify each dependency:** a dependency must be clearly better than an internal implementation or actively
   and continuously improved.
3. **No new dependencies:** write everything not already used.

## Decision

Chosen option: **2, justify each dependency.**

- A dependency is allowed only when it is clearly better than what Lux would write, or it is actively and
  continuously improved upstream. FFmpeg, dav1d, SDL, OpenSSL, Astro, Starlight and Playwright are examples.
- A small, stale or narrowly used dependency is replaced by an internal implementation when that is reasonable.
- The pull request that adds a dependency, or a new use of one, states which of the two grounds applies, with its
  purpose, transitive weight and maintenance evidence, and adds a row to the
  [dependency audit](../dependency-audit.md).
- Security alerts are never accepted or dismissed to keep a dependency. They are fixed, or the dependency is
  upgraded or replaced.
- The audit is repeated before each release. Each replacement gets its own issue, smallest first.

ADR-0014 still applies to every dependency this rule allows.

## Consequences

**Positive**
- Every dependency has a recorded reason, and stale or narrow ones have a path out.

**Negative / costs**
- Adding a dependency takes a written justification, and replacements take engineering time.

**Follow-ups**
- #1350 and #1351, from the first audit.
