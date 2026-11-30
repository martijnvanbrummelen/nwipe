/**
 * @name Wall-clock difference or comparison
 * @description Subtracting or comparing two wall-clock readings (time(), gettimeofday(),
 *              clock_gettime(CLOCK_REALTIME)) gives a wrong result when the
 *              system clock is stepped (NTP, date -s, RTC sync). Use a
 *              nwipe_monotonic_* helper for durations and intervals.
 * @kind problem
 * @problem.severity warning
 * @precision medium
 * @id nwipe/wallclock-duration
 * @tags reliability correctness
 */

import cpp
import semmle.code.cpp.dataflow.new.TaintTracking

/** A call that reads the wall clock. */
predicate wallClockRead(DataFlow::Node n) {
  // t = time(NULL)  and  time(&t)
  exists(FunctionCall fc | fc.getTarget().hasGlobalName("time") |
    n.asExpr() = fc or n.asDefiningArgument() = fc.getArgument(0)
  )
  or
  // gettimeofday(&tv, ...)
  exists(FunctionCall fc | fc.getTarget().hasGlobalName("gettimeofday") |
    n.asDefiningArgument() = fc.getArgument(0)
  )
  or
  // clock_gettime(CLOCK_REALTIME, &ts)  -- CLOCK_REALTIME == 0
  exists(FunctionCall fc |
    fc.getTarget().hasGlobalName("clock_gettime") and
    fc.getArgument(0).getValue() = "0" and
    n.asDefiningArgument() = fc.getArgument(1)
  )
}

module WallConfig implements DataFlow::ConfigSig {
  predicate isSource(DataFlow::Node n) { wallClockRead(n) }

  predicate isSink(DataFlow::Node n) {
    exists(SubExpr s | n.asExpr() = s.getAnOperand())
    or
    exists(ComparisonOperation r | n.asExpr() = r.getAnOperand())
    or
    exists(FunctionCall fc | fc.getTarget().hasGlobalName("difftime") |
      n.asExpr() = fc.getAnArgument()
    )
  }

  // A field read from a wall-clock struct is wall-clock too
  // (tv.tv_sec, ts->tv_nsec, struct passed by value or by pointer).
  predicate isAdditionalFlowStep(DataFlow::Node a, DataFlow::Node b) {
    exists(FieldAccess fa | b.asExpr() = fa |
      a.asExpr() = fa.getQualifier() or a.asIndirectExpr() = fa.getQualifier()
    )
    or
    // A wall-clock value stored in a struct field (c->start_time = time(NULL))
    // makes every read of that field wall-clock, in any function or thread.
    exists(Field f, AssignExpr asg, FieldAccess rd |
      asg.getLValue() = f.getAnAccess() and
      a.asExpr() = asg.getRValue() and
      rd = f.getAnAccess() and
      not rd = asg.getLValue() and
      b.asExpr() = rd
    )
  }
}

module WallFlow = TaintTracking::Global<WallConfig>;

/** `e` carries a wall-clock value. */
predicate wall(Expr e, Expr src) {
  exists(DataFlow::Node so, DataFlow::Node si |
    WallFlow::flow(so, si) and si.asExpr() = e and
    (src = so.asExpr() or src = so.asDefiningArgument())
  )
}

/**
 * A "wallclock-diff-ok" comment marks a deliberate wall-clock difference
 * (e.g. clock-change detection). Put it on the subtraction/comparison, or on
 * BOTH clock reads. A plain "wallclock-ok" (timestamp for display/log) does
 * not suppress this query: such a value must not be used for a duration.
 */
predicate suppressed(Expr e) {
  exists(Comment c |
    c.getFile() = e.getFile() and
    c.getLocation().getStartLine() = e.getLocation().getStartLine() and
    c.getContents().matches("%wallclock-diff-ok%")
  )
}

/** `e` subtracts or compares wall-clock readings `srcA` and `srcB`. */
predicate flagged(Expr e, Expr srcA, Expr srcB) {
  exists(Expr a, Expr b |
    (
      // end - start
      exists(SubExpr s | e = s and a = s.getLeftOperand() and b = s.getRightOperand())
      or
      // deadline / interval / tick checks: now > last + 60, prev == time(NULL)
      exists(ComparisonOperation r | e = r and a = r.getLeftOperand() and b = r.getRightOperand())
      or
      exists(FunctionCall fc | fc.getTarget().hasGlobalName("difftime") |
        e = fc and a = fc.getArgument(0) and b = fc.getArgument(1)
      )
    ) and
    wall(a, srcA) and
    wall(b, srcB) and
    not suppressed(e) and
    not (suppressed(srcA) and suppressed(srcB))
  )
}

from Expr e
where
  flagged(e, _, _) and
  // one result per statement: (tv_sec - tv_sec) + (tv_nsec - tv_nsec) is one finding
  not exists(Expr e2 |
    flagged(e2, _, _) and
    e2.getEnclosingStmt() = e.getEnclosingStmt() and
    e2.getLocation().getStartColumn() < e.getLocation().getStartColumn()
  )
select e, "Wall-clock values subtracted or compared: $@ and $@. Use a nwipe_monotonic_* helper for durations, or mark a deliberate difference with a 'wallclock-diff-ok' comment.",
  min(Expr s, Expr t | flagged(e, s, t) | s order by s.getLocation().getStartLine()), "this reading",
  max(Expr s, Expr t | flagged(e, s, t) | t order by t.getLocation().getStartLine()), "this reading"
