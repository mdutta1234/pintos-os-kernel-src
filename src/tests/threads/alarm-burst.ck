# -*- perl -*-
use strict;
use warnings;
use tests::tests;
check_expected ([<<'EOF']);
(alarm-burst) begin
(alarm-burst) Creating 100 threads that all sleep until the same tick.
(alarm-burst) No thread woke early.
(alarm-burst) All 100 threads woke within 100 ticks of each other.
(alarm-burst) end
EOF
pass;
