<!-- Written by tests/benchmarks/parts (task T-104) from the posted programs: do not edit. -->
# BP3: the G and M codes and address letters each post writes

Read from the programs in this folder (outside comments; G00 counts as G0). For the proving checklist (docs/proving/checklist.md): every code a program uses is one to check in the control's manual before the air cut.

| Post | Program | G codes | M codes | Other words |
|-|-|-|-|-|
| fanuc | BP3_OP1 | G0 G1 G2 G3 G17 G20 G28 G40 G41 G43 G49 G54 G80 G81 G83 G84 G90 G91 G94 G98 G99 | M3 M5 M6 M8 M9 M30 | D F H I J O Q R S T X Y Z |
| fanuc | BP3_OP2 | G0 G1 G2 G3 G17 G20 G28 G40 G43 G49 G55 G80 G90 G91 G94 | M3 M5 M6 M8 M9 M30 | F H I J O S T X Y Z |
| generic-iso | BP3_OP1 | G0 G1 G2 G3 G17 G20 G40 G41 G43 G49 G53 G54 G80 G81 G83 G84 G90 G94 G98 G99 | M3 M5 M6 M8 M9 M30 | D F H I J O Q R S T X Y Z |
| generic-iso | BP3_OP2 | G0 G1 G2 G3 G17 G20 G40 G43 G49 G53 G55 G80 G90 G94 | M3 M5 M6 M8 M9 M30 | F H I J O S T X Y Z |
| haas-classic | BP3_OP1 | G0 G1 G2 G3 G17 G20 G40 G41 G43 G49 G53 G54 G80 G81 G83 G84 G90 G94 G98 G99 | M3 M5 M6 M8 M9 M30 | D F H I J O Q R S T X Y Z |
| haas-classic | BP3_OP2 | G0 G1 G2 G3 G17 G20 G40 G43 G49 G53 G55 G80 G90 G94 | M3 M5 M6 M8 M9 M30 | F H I J O S T X Y Z |
| haas-ngc | BP3_OP1 | G0 G1 G2 G3 G17 G20 G40 G41 G43 G49 G53 G54 G80 G81 G83 G84 G90 G94 G98 G99 | M3 M5 M6 M8 M9 M30 | D F H I J O Q R S T X Y Z |
| haas-ngc | BP3_OP2 | G0 G1 G2 G3 G17 G20 G40 G43 G49 G53 G55 G80 G90 G94 | M3 M5 M6 M8 M9 M30 | F H I J O S T X Y Z |
| mazak-matrix | BP3_OP1 | G0 G1 G2 G3 G17 G20 G28 G40 G41 G43 G49 G54 G80 G81 G83 G84 G90 G91 G94 G98 G99 | M3 M5 M6 M8 M9 M30 | D F H I J O Q R S T X Y Z |
| mazak-matrix | BP3_OP2 | G0 G1 G2 G3 G17 G20 G28 G40 G43 G49 G55 G80 G90 G91 G94 | M3 M5 M6 M8 M9 M30 | F H I J O S T X Y Z |
| mazak-smooth | BP3_OP1 | G0 G1 G2 G3 G17 G20 G28 G40 G41 G43 G49 G54 G80 G81 G83 G84 G90 G91 G94 G98 G99 | M3 M5 M6 M8 M9 M30 | D F H I J O Q R S T X Y Z |
| mazak-smooth | BP3_OP2 | G0 G1 G2 G3 G17 G20 G28 G40 G43 G49 G55 G80 G90 G91 G94 | M3 M5 M6 M8 M9 M30 | F H I J O S T X Y Z |
