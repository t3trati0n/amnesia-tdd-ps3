#!/usr/bin/env python3
"""Let objects that only creep go to sleep.

Newton starts its sleep timer anew whenever an acceleration is above a limit.
A light object that rolls on a bumpy floor at a few millimetres per second goes
over it in every step and never sleeps; one bottle in 00_rainy_hall then costs
6 ms per step on a PS3. Slower than 3 cm/s and 1 rad/s (3 for light things), only the time counts,
and two seconds are enough. A falling object is faster than that after one step.
"""
import pathlib, sys

p = pathlib.Path(sys.argv[1]) / "physics" / "dgWorldDynamicUpdate.cpp"
s = p.read_text(errors="surrogateescape")
crlf = "\r\n" in s
s = s.replace("\r\n", "\n")
for a, b in [
    ("				if ((maxAccel > m_world->m_sleepTable[DG_SLEEP_ENTRIES - 1].m_maxAccel) ||\n",
     "				// Something light on its own, such as a rolling bottle, may turn faster.\n"
     "				const bool light = (count == 1) && (bodyArray[0].m_body->m_invMass.m_w >= dgFloat32 (0.5f));\n"
     "				const bool creeps = (maxSpeed < dgFloat32 (0.0009f)) && (maxOmega < (light ? dgFloat32 (9.0f) : dgFloat32 (1.0f)));\n"
     "				if (!creeps && ((maxAccel > m_world->m_sleepTable[DG_SLEEP_ENTRIES - 1].m_maxAccel) ||\n"),
    ("					(maxOmega > m_world->m_sleepTable[DG_SLEEP_ENTRIES - 1].m_maxOmega)) {\n",
     "					(maxOmega > m_world->m_sleepTable[DG_SLEEP_ENTRIES - 1].m_maxOmega))) {\n"),
    ("					dgInt32 index = 0;\n					for (dgInt32 i = 0; i < DG_SLEEP_ENTRIES; i ++) {\n",
     "					dgInt32 index = DG_SLEEP_ENTRIES - 1;\n					for (dgInt32 i = 0; i < DG_SLEEP_ENTRIES; i ++) {\n"),
    ("					if (timeScaleSleepCount > m_world->m_sleepTable[index].m_steps) {\n",
     "					if (timeScaleSleepCount > (creeps ? GetMin (m_world->m_sleepTable[index].m_steps, dgInt32 (120)) : m_world->m_sleepTable[index].m_steps)) {\n"),
]:
    if s.count(a) != 1:
        sys.exit("Newton sleep patch did not apply")
    s = s.replace(a, b)
if crlf:
    s = s.replace("\n", "\r\n")
p.write_text(s, errors="surrogateescape", newline="")
