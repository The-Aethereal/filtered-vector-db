"""Counts visits per day to learn whether people come back, without knowing who they are.

The browser remembers its own first visit and sends one word a day: "new" (first visit ever), "next_day"
(the first visit was yesterday) or "later". The server adds 1 to a number. No identifier, address or
search is stored. Next-day return for day D = next_day on D+1 / new on D.

    python -m web.visits [web/var/state/visits.json]      prints the table
"""
import datetime
import json
import os
import sys
import threading

KINDS = ("new", "next_day", "later")


class Visits:
    def __init__(self, path):
        self._path = path
        self._lock = threading.Lock()
        self._dirty = False
        try:
            with open(path, encoding="utf-8") as f:
                self.days = json.load(f)
        except (FileNotFoundError, ValueError):
            self.days = {}

    def add(self, kind, today=None):
        day = str(today or datetime.datetime.now(datetime.timezone.utc).date())
        with self._lock:
            row = self.days.setdefault(day, dict.fromkeys(KINDS, 0))
            row[kind] += 1
            self._dirty = True

    def save(self):
        with self._lock:
            if not self._dirty:
                return
            os.makedirs(os.path.dirname(self._path), exist_ok=True)
            with open(self._path + ".tmp", "w", encoding="utf-8") as f:
                json.dump(self.days, f, indent=1, sort_keys=True)
            os.replace(self._path + ".tmp", self._path)
            self._dirty = False


def table(days):
    lines = ["day         new  next_day  later  came back the next day"]
    for day in sorted(days):
        row = days[day]
        after = str(datetime.date.fromisoformat(day) + datetime.timedelta(days=1))
        back = ("%.0f %%" % (100 * days[after]["next_day"] / row["new"])) if after in days and row["new"] else "-"
        lines.append("%s %5d %9d %6d  %s" % (day, row["new"], row["next_day"], row["later"], back))
    return "\n".join(lines)


if __name__ == "__main__":
    default = os.path.join(os.path.dirname(os.path.abspath(__file__)), "var", "state", "visits.json")
    with open(sys.argv[1] if len(sys.argv) > 1 else default, encoding="utf-8") as f:
        print(table(json.load(f)))
