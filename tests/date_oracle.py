from datetime import datetime, timedelta, timezone
from pathlib import Path
from random import Random
import subprocess
import sys
from tempfile import TemporaryDirectory


def generate():
    epoch = datetime(1970, 1, 1, tzinfo=timezone.utc)
    random = Random(3891)
    yield "import date"
    years = [4, 100, 400, 1582, 1600, 1700, 1800, 1900, 1969, 1970, 2000, 2100, 2400]
    years.extend(random.randint(2, 9998) for _ in range(256))
    for year in years:
        minutes = random.randint(-1439, 1439)
        zone = timezone(timedelta(minutes=minutes))
        dt = datetime(year, 1, 1, tzinfo=zone) + timedelta(seconds=random.randrange(365 * 86400))
        timestamp = int((dt - epoch).total_seconds())
        reference = dt.isoformat(sep=" ")
        assert len(reference) == 25
        iso_zone = reference[19:]
        yield f'assert(date.format(date.from_timestamp({timestamp}, "{iso_zone}"), "YYYY-MM-DD HH:mm:ssZZ") == "{reference}")'
        yield f'assert(date.timestamp(date.parse("{reference}", "YYYY-MM-DD HH:mm:ssZZ")) == {timestamp})'


def main():
    with TemporaryDirectory(prefix="blit-date-") as directory:
        source = Path(directory) / "oracle.bl"
        source.write_text("\n".join(generate()) + "\n", encoding="utf-8")
        result = subprocess.run([sys.argv[1], source], capture_output=True, text=True, timeout=20)
        if result.returncode or result.stdout or result.stderr:
            raise RuntimeError(f"Blit exited with {result.returncode}\n{result.stdout}\n{result.stderr}")


if __name__ == "__main__":
    main()
