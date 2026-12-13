# Senemos kernel deployment control

Use the cumulative Linux 7.3.8 unstable candidate. The kernel and its
`-deploy-control` companion share the upstream version, RPM revision and
Fedora distribution tag. Keep the current rescue and the approved kernel.

1. Run `test-boot.sh` and `prepare-boot.sh PARENT_SOURCES OUTPUT_DIRECTORY`
   for the paired Source5 and Source6 inputs. Run `test.sh /absolute/path/to/assembled.spec`, then
   `split-spec.sh ASSEMBLED_SPEC NEW_SPEC` after all cumulative source
   layers have been applied. Review the result, seal the full SRPM using
   the existing allocator and compare every member to the previous build.
2. Run `submit-kernel.sh SUCCESSFUL_PARENT_ID SRPM SHA256 NEW_PRIVATE_RUN KERNEL_PREPARATION_FILE`.
   The RPM build requests a 1,200 second COPR timeout. Queueing and signing
   are separate. A timeout fails the candidate. Never count it as a release.
3. After success the monitor submits the companion to the same project.
   To resume a stopped monitor use `follow-kernel.sh PRIVATE_RUN KERNEL_PREPARATION_FILE`.
   For a successful kernel built by an existing allocator, use
   `submit-after.sh BUILD_ID SUBMITTED_SRPM NEW_PRIVATE_DIRECTORY` once.
   Reconcile any ambiguous submission with the COPR queue first.
4. After terminal success, run `verify-release.sh PRIVATE_DEPLOY_DIRECTORY`
   to check the companion build ID, worker inputs, signed SRPM, signed noarch RPM
   and repository metadata before the existing virtual boot and A/B flow.
   The exact core dependency holds DNF installation until the matching
   package exists. Keep the existing acceptance checks and recovery policy.
5. Run `/usr/libexec/senemos/deploy-control/KERNEL_RELEASE/verify [ROOT]`
   against an installed kernel. No service, package transaction or reboot
   is started by the verifier.

The COPR companion build fetches the submitted build's signed SRPM and four
binary packages, matches the source member digests, verifies the module
signatures and inspects the boot images. The binary companion contains
only an offline verifier and its versioned file inventory. Source-only and
unstripped object checks remain in the kernel build. Only this build requests network access. The worker expects
the Rawhide AArch64 layout and the pinned project key in Source633.
