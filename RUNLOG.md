# Experiment Run Log (`RUNLOG.md`)

This log tracks the progression of protocol iterations, parameter tuning, and results on both Profile A and Profile B.

| Run ID | Profile | Duration (s) | Playout Delay (ms) | Miss Rate (%) | Overhead | Result | Key Changes & Rationale |
|---|---|---|---|---|---|---|---|
| 1 (Base) | A | 10 | 60 | 1.80% | 1.02x | INVALID | Naive baseline forwarding. No recovery, drops cause instant glitches. |
| 2 | A | 10 | 60 | 0.20% | 1.60x | VALID | Implemented custom wire format with Type 0 (Media) and Type 1 (FEC block $K=2$). Added adaptive clock-based NACK (Type 3) and retransmissions (Type 2). |
| 3 | B | 10 | 100 | 0.60% | 1.77x | VALID | Tested same protocol on Profile B. Shows robust recovery under 5% loss and 20-80ms delay. |
| 4 | A | 10 | 50 | 0.60% | 1.72x | VALID | Reduced playout delay on Profile A. Miss rate remains low, but overhead increases slightly due to more aggressive NACK triggers. |
| 5 | A | 10 | 40 | 2.00% | 1.87x | INVALID | Reduced playout delay to 40ms (the maximum delay of Profile A). Any lost packets cannot be recovered in time because the round-trip time exceeds the deadline. |
| 6 | A | 10 | 45 | 1.00% | 1.81x | VALID | Found boundary playout delay for Profile A. Miss rate is exactly at the 1.00% cap. |
| 7 | A | 30 | 45 | 0.80% | 1.80x | VALID | Long-duration check (30s) on Profile A at 45ms. Miss rate stays safely under 1%. |
| 8 | B | 10 | 90 | 1.40% | 1.87x | INVALID | Explored lower boundary on Profile B. 90ms is too short for retransmissions to arrive. |
| 9 | B | 10 | 95 | 0.80% | 1.80x | VALID | Found tentative boundary playout delay of 95ms on Profile B. |
| 10 | B | 30 | 95 | 1.20% | 1.80x | INVALID | Longer run on Profile B at 95ms fails because consecutive drops require ARQ, which fails to arrive within 95ms using clock-based NACK. |
| 11 | B | 30 | 100 | 1.33% | 1.76x | INVALID | Clock-based NACK triggers too late (60ms) under 100ms playout delay, preventing timely retransmission arrivals. |
| 12 | B | 30 | 120 | 2.47% | 1.62x | INVALID | Playout delay increase to 120ms actually worsened miss rate because the proportional clock-based NACK threshold (72ms) made NACKs too late. |
| 13 | B | 30 | 100 | 0.67% | 1.92x | VALID | Implemented **Gap-based NACK** (immediate trigger when a gap in incoming sequence numbers is detected) combined with an optimized clock-based backup NACK. Successfully recovered double drops in time. |
| 14 | B | 30 | 95 | 2.60% | 2.03x | INVALID | Retesting 95ms with the gap-based logic. The overhead exceeds the 2.0x cap due to aggressive gap-based NACKing under tight deadlines, and misses still exceed 1%. |
| 15 | A | 30 | 45 | 0.80% | 1.77x | VALID | **Final validation run (Profile A)**. Removed gap-based NACKs to prevent rate-limit starvation. Implemented dynamic minimum delay tracking to set NACK threshold safely. Misses and overhead are both well below limits. |
| 16 | B | 30 | 100 | 0.93% | 1.77x | VALID | **Final validation run (Profile B)**. Verified that the dynamic clock-based NACK strategy is highly robust, successfully recovering double losses while keeping overhead at a lean 1.77x. |

## Final Targets
- **Profile A**: **45 ms** playout delay (VALID)
- **Profile B**: **100 ms** playout delay (VALID)
