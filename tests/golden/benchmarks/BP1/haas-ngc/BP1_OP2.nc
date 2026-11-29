%
O01002 (BP1 OP2 FLIPPED - X0 Y0 Z0 ON MACHINED CORNER)
(Document BP1 setup OP2)
(Machine Generic VMC, Haas NGC style VF-2 class)
(T1 D2. faceMill 2 in 45 deg 4-insert face mill)
(T9 D0.5 chamferMill 1/2 in 90 deg carbide chamfer mill)
G20
G17 G40 G49 G80 G90 G94
G187 P2
(Face to thickness)
G00 G53 G49 Z0.
(T1 2 in 45 deg 4-insert face mill in CAT40 shell mill arbour 3/4 in pilot, 50.8 mm gauge)
T1 M06
T9
G20
G00 G90 G55 G17 X-1.2037 Y0.7963
S2506 M03
G43 H1 Z1.095
M08
Z0.195
G01 Z0. F19.73
X7.2037 F39.46
Y2.
X-1.2037
Y3.2037
X7.2037
Z0.195
G00 Z1.095
G00 G53 G49 Z0.
M05
M09
(Chamfer perimeter)
(T9 1/2 in 90 deg carbide chamfer mill in CAT40 ER32 collet chuck, 70 mm gauge)
T9 M06
G20
G00 G90 G55 G17 X-0.0118 Y0.
S8100 M03
G43 H9 Z1.095
M08
Z0.195
G01 Z0.095 F57.28
Z-0.0318
Y4. F114.55
G02 X0. Y4.0118 I0.0118 J0.
G01 X6.
G02 X6.0118 Y4. I0. J-0.0118
G01 Y0.
G02 X6. Y-0.0118 I-0.0118 J0.
G01 X0.
G02 X-0.0118 Y0. I0. J0.0118
G01 Z0.195
G00 Z1.095
G00 G53 G49 Z0.
M05
M09
G00 G53 Y0.
G187
M30
%
