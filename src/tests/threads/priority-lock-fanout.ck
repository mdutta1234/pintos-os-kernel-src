# -*- perl -*-
use strict;
use warnings;
use tests::tests;
check_expected ([<<'EOF']);
(priority-lock-fanout) begin
(priority-lock-fanout) 30 threads queued on one lock.
(priority-lock-fanout) Holder priority is now 51 (donated by the highest waiter).
(priority-lock-fanout) Highest priority thread acquired first: yes.
(priority-lock-fanout) Acquisition order follows priority: yes.
(priority-lock-fanout) Holder priority restored to 31.
(priority-lock-fanout) end
EOF
pass;
