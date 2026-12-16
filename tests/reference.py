"""Compare firmware vectors against the reference FIT and body composition libraries."""

import subprocess
import sys
from datetime import UTC, datetime

import renpho_escs20m as qn
from garminconnect.fit import FitEncoderWeight

d = datetime.fromtimestamp(1797292800, tz=UTC)
f = FitEncoderWeight()
f.write_file_info(time_created=d)
f.write_file_creator()
f.write_device_info(d)
f.write_weight_scale(
    d,
    weight=70.50,
    percent_fat=16,
    percent_hydration=59.5,
    bone_mass=3.15,
    muscle_mass=35.2,
    basal_met=1400,
    bmi=23,
)
f.finish()
encoded, *samples = subprocess.check_output([sys.argv[1]], text=True).splitlines()
assert bytes.fromhex(encoded) == f.getvalue(), (encoded, f.getvalue().hex())
print("Exact Garmin FIT match including CRC")
for sample in samples:
    sex, w, z, *got = map(int, sample.split())
    inputs = (w / 100, 1.76, 39, qn.Sex(sex))
    valid = 150 <= z <= 1200
    fat = (
        qn.calculate_body_fat(*inputs, resistance=z, athlete=False, algorithm=4)
        if valid
        else -1
    )
    if 0 < fat < 100:
        m = qn.BodyMetrics(*inputs, body_fat_percentage=fat)
        expected = list(
            map(
                round,
                [
                    fat * 10,
                    m.body_water_percentage * 10,
                    m.bone_mass * 100,
                    w * m.skeletal_muscle_percentage / 100,
                    m.basal_metabolic_rate,
                    m.body_mass_index * 10,
                ],
            )
        )
    else:
        expected = [0] * 6
    assert all(
        abs(a - b) <= int(i == 3) for i, (a, b) in enumerate(zip(got, expected))
    ), (sample, expected)
print(len(samples), "composition/weight-only vectors verified")
