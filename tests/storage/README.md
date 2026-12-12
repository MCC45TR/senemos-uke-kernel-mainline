# Checking Uke UFS queues

Run the two test scripts with Bash on the build host. Run
`bash ufs-mcq.sh` on a healthy, accepted Uke boot as root, with the adjacent
files in the same trusted directory and no concurrent tracing or performance
measurement. The test preallocates one 32 MiB regular file on ext4. It
verifies queue completions for that extent and checks the data again with
direct I/O. A fragmented extent stops the test. Do not retry in a loop.

Add `--extended` for one minute of read-only random I/O across the same file
at a target of 256 operations per second per worker, followed by 30 seconds
without generated load. Allow at least two minutes. The trace instance is
removed before the longer run. The extended mode compares three intervals
using the block device counters and controller runtime PM accounting.

Block counters cover the entire disk including unrelated activity. Weighted
milliseconds accumulate outstanding requests, so they can exceed elapsed
time. Use fio for workload latency. Runtime suspension measures the host
controller. It cannot establish Hibern8 residency, WriteBooster utilization
or watts. Background maintenance and WriteBooster fields describe the
instants at which health is queried. The test never changes those policies.
