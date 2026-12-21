# SPDX-License-Identifier: GPL-3.0-or-later
"""Read and write the subset of MapSeedClass settings used by the Linux generator."""
from pathlib import Path
import re


# Keep the order used by MapSeedClass::Save_File. Only the fields marked
# None can vary. In particular, MapType and WaterAmount form a pair.
_FIELDS = dict(Width=None, Height=None, NumPlayers=None, Seed=None, MapType=None,
               Theater=0, Time=0, RegionSize=0, Ruggedness=0, Accessibility=100,
               WaterAmount=None, Tiberium=None, TiberiumLayout=0, Vegetation=0,
               UrbanPresence=0, Resources=1)
_WATER = {None: (3, 0), "lake": (3, 15), "islands": (0, 100)}
_MAX_BYTES = 64 * 1024


def _check(players, seed, size, ore):
    for name, value, low, high in (("NumPlayers", players, 2, 8), ("Seed", seed, 0, 65535),
                                   ("Width/Height", size, 0, 3), ("Tiberium", ore, 0, 100)):
        if type(value) is not int or not low <= value <= high:
            raise ValueError(f"SED {name} must be an integer between {low} and {high}")


# Match MapGenerator::export_options. A replay can carry these five
# numbers, but never a path or a command to create a new map.
_TERRAIN = ("", "-Lake", "-Islands")
_SIZE = ("", "-Medium", "-Large", "-Huge")


def generated_name(players, seed, terrain, size, ore):
    _check(players, seed, size, ore)
    if type(terrain) is not int or terrain not in range(len(_TERRAIN)):
        raise ValueError("invalid random map terrain")
    density = "" if ore == 40 else f"-Ore{ore}"
    return f"Field-{players}P-{seed}{_TERRAIN[terrain]}{_SIZE[size]}{density}.map"


def generated_settings(name):
    match = re.fullmatch(r"Field-([2-8])P-([0-9]{1,5})(-Lake|-Islands)?"
                         r"(-Medium|-Large|-Huge)?(?:-Ore([0-9]{1,3}))?\.map", name)
    if not match:
        return None
    players, seed, terrain, size, ore = match.groups("")
    values = [int(players), int(seed), _TERRAIN.index(terrain), _SIZE.index(size), int(ore or 40)]
    try:
        return values if generated_name(*values) == name else None
    except ValueError:
        return None


def encode(players, seed, water=None, size=0, ore=40):
    """Return an ASCII, CRLF-terminated [RandomMap] section for the engine."""
    _check(players, seed, size, ore)
    if water not in (None, "lake", "islands"):
        raise ValueError("expected no water, lake or islands")
    kind, amount = _WATER[water]
    fields = dict(_FIELDS, Width=size, Height=size, NumPlayers=players, Seed=seed,
                  MapType=kind, WaterAmount=amount, Tiberium=ore)
    lines = "".join(f"{name}={value}\r\n" for name, value in fields.items())
    return ("[RandomMap]\r\n" + lines).encode("ascii")


def load(path):
    """Return (players, seed, water, size, ore) without forwarding any input text."""
    path = Path(path)
    if path.suffix.lower() != ".sed":
        raise ValueError("expected a .sed map seed file")
    if not path.is_file():
        raise ValueError(f"expected a regular file for SED settings: {path}")
    with path.open("rb") as stream:
        data = stream.read(_MAX_BYTES + 1)
    if len(data) > _MAX_BYTES or b"\0" in data:
        raise ValueError("expected a text SED file of at most 64 KiB")

    names = {name.lower(): name for name in _FIELDS}
    names["description"] = "Description"
    section = False
    fields = {}
    for number, raw in enumerate(data.decode("utf-8-sig", errors="replace").splitlines(), 1):
        line = raw.partition(";")[0].partition("#")[0].strip()
        if not line:
            continue
        if line.lower() == "[randommap]" and not section:
            section = True
            continue
        if not section or line.startswith("["):
            raise ValueError(f"SED line {number}: expected one [RandomMap] section")
        key, sep, value = line.partition("=")
        name = names.get(key.strip().lower())
        if not sep or name is None:
            raise ValueError(f"SED line {number}: unsupported setting {key.strip()[:64]}")
        if name in fields:
            raise ValueError(f"SED line {number}: duplicate {name}")
        if name == "Description":
            # MapSeedClass stores this display label as comma-separated
            # UTF-16 code units. It has no effect on generated terrain.
            fields[name] = None
            continue
        value = value.strip()
        if not value.isascii() or not value.isdecimal() or len(value) > 10:
            raise ValueError(f"SED line {number}: expected a decimal integer for {name}")
        fields[name] = int(value)

    if not section:
        raise ValueError("SED is missing [RandomMap]")
    for name, expected in _FIELDS.items():
        if name not in fields:
            raise ValueError(f"SED is missing {name}")
        if expected is not None and fields[name] != expected:
            raise ValueError(f"unsupported SED {name}={fields[name]} (expected {expected})")
    if fields["Width"] != fields["Height"]:
        raise ValueError("SED Width and Height must match")
    players, seed, size, ore = (fields[k] for k in ("NumPlayers", "Seed", "Width", "Tiberium"))
    _check(players, seed, size, ore)
    pair = fields["MapType"], fields["WaterAmount"]
    for water, values in _WATER.items():
        if pair == values:
            return players, seed, water, size, ore
    raise ValueError(f"unsupported SED MapType={pair[0]}, WaterAmount={pair[1]} "
                     "(expected 3/0 for land, 3/15 for a lake or 0/100 for islands)")
