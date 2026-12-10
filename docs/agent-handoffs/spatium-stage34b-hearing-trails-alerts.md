# SPATIUM Stage 34B — ordered hearing, trails, alerts

Task #341. Base 8ac2c903. Reuse shared Bvh<3,size_t> via a Senses-local temporary ordinal adapter for all four perception phases. Hearing indexes ears, trails index nonexpired marker positions, alerts index feet. Query conservative expanded AABB, retain exact fixed predicates and original iteration/budget/tie/order, destroy each phase index before mutating its source. Correct Stage 34A comment: Fixed products round half up, not truncate; one-metre margin remains conservative. No persistent state or GPU authority.

Added large-roster independent hearing callback/skip, trail tie and alert capacity/order regressions. Source inspection/JSON validation only: C++ compile, CTest, replay, physical performance and catalog generation/check/list not run. No main merge. Next target selection and AI graph/spatial ownership audit.
