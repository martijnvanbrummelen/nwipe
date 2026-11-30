/**
 * @name Unreviewed wall-clock read
 * @description Every read of the wall clock (time(), gettimeofday(),
 *              clock_gettime(CLOCK_REALTIME)) must be marked with a
 *              "wallclock-ok" comment saying why the wall clock is wanted
 *              (log/PDF timestamp, ...), or "wallclock-diff-ok" if it is
 *              deliberately subtracted (clock-change detection). Durations and
 *              intervals must use the nwipe_monotonic_* helpers instead.
 * @kind problem
 * @problem.severity warning
 * @precision high
 * @id nwipe/wallclock-read
 * @tags reliability correctness
 */

import cpp

predicate wallClockCall(FunctionCall fc) {
  fc.getTarget().hasGlobalName(["time", "gettimeofday"])
  or
  fc.getTarget().hasGlobalName("clock_gettime") and
  fc.getArgument(0).getValue() = "0" // CLOCK_REALTIME
}

predicate marked(FunctionCall fc) {
  exists(Comment c |
    c.getFile() = fc.getFile() and
    c.getLocation().getStartLine() = fc.getLocation().getStartLine() and
    c.getContents().matches(["%wallclock-ok%", "%wallclock-diff-ok%"])
  )
}

from FunctionCall fc
where
  wallClockCall(fc) and
  not marked(fc) and
  fc.getFile().fromSource() and
  // third-party code we don't maintain
  not fc.getFile().getRelativePath().matches("src/PDFGen/%")
select fc, "Wall-clock read without a 'wallclock-ok' comment. Use a nwipe_monotonic_* helper for durations, or mark why the wall clock is needed."
