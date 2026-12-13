# Xiaomi Uke MI FC2 peer metadata

This layer retains the existing Qualcomm charger-log endpoint on
Xiaomi Uke and serves numeric metadata on root reads. Other boards
keep the existing driver behavior. The firmware reply belongs to
the diagnostic read. Use independent attachment and authentication
evidence when interpreting the metadata.

Run project-spec.mjs with the verified cumulative spec, the chosen
free Source index and the archive SHA-256. Build from the resulting
spec together with the cumulative source set. The boot config hook
adds the existing ULog option after the inherited camera and power
configuration. The
inverse projection lets the existing historical config checks retain
their exact baselines. Both source hooks restore their inputs.
