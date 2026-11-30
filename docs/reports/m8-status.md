# M8 status: what is done and what is not

M8 is not closed. Its exit gate is the three benchmark parts cut on real machines with no hand edits (T-105), and no
program has been run on a control yet. This page lists, task by task, what is done without a machine and what is left,
and who can do what is left.

Measured figures are from `docs/reports/performance.md` (quiet development machine, commit e7fb095).

## By task

| Task | Done | Left | Who |
|---|---|---|---|
| T-100 performance | Every row of the section 9 table measured on the development machine (High tier). 16 of 21 rows met. | Four rows not met (below). One row, cold start, not measured. Nothing measured on a Low reference machine, which is what the acceptance asks for. | Cold start: a reboot of the development machine. Low tier: a Low reference machine, which the project does not have. |
| T-101 packaging | Windows portable zip and per-user installer, 150 MB, pruned, licences and source offers included, smoke test loads every delay-loaded OpenCASCADE toolkit. | Install and run on a clean Windows 10 22H2 and Windows 11 virtual machine. Linux AppImage and macOS dmg (deferred: `docs/PORTING_DEBT.md`). | The owner (a virtual machine needs system settings changed). |
| T-102 signing and release | Policy, roles, MFA checklist, release workflow with checksums, SignPath application drafted. | Submit the application. Add a required reviewer to the GitHub `release` environment. Installers are unsigned until SignPath accepts. | The owner. |
| T-103 accessibility | Keyboard reach, accessible names, contrast and scaling audits pass (`docs/reports/accessibility.md`). | A real screen reader (Narrator) has not been run. | The owner, or anyone with Narrator on. |
| T-104 benchmark documents | BP1 to BP3 modelled, programmed, posted, goldens stored, proving checklist written. | Nothing. | |
| T-105 machine proving | Nothing that needs a machine. Posts are written against the control manuals only. | All of it: machine definitions checked against the real machines, a proving program per control run in air, BP1 to BP3 cut and measured. **This is the v1 exit gate.** | People who run the machines. |
| T-106 user documentation | Getting started, post editing, library sharing, files and recovery, screenshots made by script. | Nothing. | |

## Performance rows not met (High tier targets)

| Row | Target | Measured | State |
|---|---|---|---|
| Open 50 MB STEP to first shaded view | 10 s | 12.9 s | Was 32.3 s before the parallel heal and one-call mesh. No further proposal that keeps the memory target. |
| Background refinement of that file | 15 s | 64.6 s | One change tried and reverted (it broke the 6 GB memory target, which was kept). Open. |
| Incremental rebuild, edit feature 50 of 100 | 0.5 s | 0.88 s | Proposal written in the report; not implemented. |
| UI-thread stall | 33 ms | 74.4 ms worst | The worst cases are a wait inside the graphics driver (`docs/KNOWN_FLAKES.md`, "Explained"). A user scrubbing the simulation can feel one hitch of about 0.1 s on this GPU and driver. No product change tried removed it. |

Also seen in this run and not explained: the hover-pick latency table has one 137 ms sample and medians of 17 ms where an
earlier, busier run had 4 ms. Three samples each; not investigated.

## Other things open

- **Posts and machining judgement.** Nobody who runs these controls has read a posted program. The choice to keep
  adaptive roughing on the aluminium parts (BP1, BP2), where it is up to 17 s slower than the old pocketing, was made
  without a machinist; on steel (BP3) it is much faster.
- **Naming.** All 20 oracle blocks pass their gate with zero wrong elements. One known limit of the oracle's "really
  gone" rule is recorded in `docs/naming/POLICY.md`; it changes wording on broken references only.
- **Tests.** `ray_doc_s4_revolve` crashed once in a full run and passed five reruns alone; the development machine is
  known to misexecute now and then. Under heavy load two simulation timing checks still fail sometimes.
- **Upstream.** The OpenCASCADE patch 0012 write-up (`docs/upstream/0012`) is a draft; whether to send it is the
  owner's decision.
- **STEP corpus.** 205 files are committed against the plan's target of 1,000 by M8. More need downloads the owner
  has to approve; only the public NIST parts were approved.
