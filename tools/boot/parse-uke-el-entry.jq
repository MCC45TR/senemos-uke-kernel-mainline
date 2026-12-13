def online_cpus:
  if test("^[0-7](-[0-7])?(,[0-7](-[0-7])?)*$") then
    split(",") | map(split("-") | map(tonumber))
    | if any(.[]; .[0] > .[-1]) then null
      else [ .[] | range(.[0]; .[-1] + 1) ] as $ids
      | if $ids == ($ids | unique) then $ids else null end
      end
  else null end;

def record:
  "^UKE_EL_ENTRY version=1 phase=(?<phase>linux_(primary|secondary)_entry)"
  + " cpu=(?<logical_cpu>[0-7]) raw_currentel=0x(?<raw>[48])"
  + " entry_el=(?<entry_el>[12]) raw_mpidr=0x(?<register>[0-9a-f]{16})"
  + " mpidr=0x(?<mpidr>[0-9a-f]{10}) mapping=(?<mapping>[01])$";

def decode:
  .line as $number
  | [.message | capture(record)] | first // null
  | if . == null then null else
      .logical_cpu |= tonumber | .entry_el |= tonumber
      | if ((.raw | tonumber) != (.entry_el * 4)) or .mapping != "1"
        or ((.phase == "linux_primary_entry") != (.logical_cpu == 0))
        or .mpidr != (.register[6:8] + "00" + .register[10:16]) then null else
          {logical_cpu, phase, mpidr: ("0x" + .mpidr),
           raw_mpidr: ("0x" + .register), raw_entry_currentel: ("0x" + .raw),
           entry_el, evidence_ref: ("sha256:" + $trace + "#line=" + ($number | tostring))}
        end
    end;

def summary_mode:
  if . == "CPU: All CPU(s) started at EL1" then "EL1"
  elif . == "CPU: All CPU(s) started at EL2" then "EL2"
  elif . == "CPU: CPUs started in inconsistent modes" then "mixed"
  else null end;

def contradicts_summary($records; $summary):
  ($records | map(.entry_el) | unique) as $levels
  | if $summary == "mixed" then ($records | length) == 8 and ($levels | length) == 1
    elif $summary != null then any($levels[]; ("EL" + tostring) != $summary)
    else false end;

def report($status; $reason; $records; $online; $summary):
  {schema_version: 1, boot_sha256: $boot, trace_sha256: $trace,
   status: $status, reason: $reason,
   boot_mode_summary: $summary,
   expected_physical: 8, observed_online: ($online | if . == null then null else length end),
   entry_el2_count: (if $status == "complete" then
       [$records[] | select(.entry_el == 2)] | length else null end),
   records: $records};

($mask | online_cpus) as $online
| [inputs | {message: ., line: input_line_number}] as $log
| [$log[] | select(.message | startswith("UKE_EL_ENTRY"))] as $lines
| [$log[].message | select(startswith("CPU: All CPU(s) started") or
        startswith("CPU: CPUs started in inconsistent modes")) | summary_mode] as $summaries
| ($summaries[0] // null) as $summary
| if ($online == null and $mask != "unknown") or ($boot | test("^[a-f0-9]{64}$") | not) then
    report("invalid"; "invalid-boot-identity-or-online-mask"; []; $online; $summary)
  elif ($summaries | length) > 1 or ($summaries | index(null)) != null then
    report("invalid"; "ambiguous-boot-mode-summary"; []; $online; null)
  elif ($lines | length) == 0 then
    report("unknown"; "no-entry-records"; []; $online; $summary)
  elif ($lines | length) > 8 then
    report("invalid"; "entry-record-limit-exceeded"; []; $online; $summary)
  else
    ($lines | map(decode)) as $records
    | ([$records[] | select(.phase == "linux_primary_entry")] | length) as $primaries
    | if any($records[]; . == null) then
        report("invalid"; "malformed-entry-record"; []; $online; $summary)
      elif $primaries > 1 or
        (($records | map(.logical_cpu) | unique | length) != ($records | length)) or
        (($records | map(.mpidr) | unique | length) != ($records | length)) then
        report("invalid"; "duplicate-entry-identity"; []; $online; $summary)
      else
        ($records | map(.online = (if $online == null then null else
            .logical_cpu as $cpu | $online | index($cpu) != null end))) as $observed
        | if contradicts_summary($records; $summary) then
            report("invalid"; "entry-records-conflict-with-boot-mode-summary"; $observed; $online; $summary)
          elif $online == null then
            report("unknown"; "online-mask-unavailable"; $observed; null; $summary)
          elif ($records | length) == 8 and $primaries == 1 and ($online | length) == 8 then
            report("complete"; null; $observed; $online; $summary)
          else report("unknown"; "incomplete-entry-or-online-evidence"; $observed; $online; $summary) end
      end
  end
