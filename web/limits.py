"""How much one client, and all clients together, may ask for."""
import ipaddress
import time
from collections import OrderedDict


class RateLimiter:
    """A token bucket per client: `rate` requests a second on average, `burst` at once."""

    def __init__(self, rate, burst, max_clients=50_000, clock=time.monotonic):
        self.rate, self.burst, self.max_clients, self.clock = rate, burst, max_clients, clock
        self._buckets = OrderedDict()  # client -> (tokens, time); least recently seen first

    def wait(self, client, cost=1):
        """Takes `cost` tokens and returns 0, or takes nothing and returns the seconds to wait."""
        now = self.clock()
        tokens, then = self._buckets.pop(client, (self.burst, now))
        tokens = min(self.burst, tokens + (now - then) * self.rate)
        wait = 0 if tokens >= cost else (cost - tokens) / self.rate
        self._buckets[client] = (tokens if wait else tokens - cost, now)
        if len(self._buckets) > self.max_clients:
            self._buckets.popitem(last=False)
        return wait


def client_of(peer, forwarded_for, proxies):
    """The address to count. X-Forwarded-For is only believed for the `proxies` we run ourselves:
    each one appends the address it saw, so the client is that many places from the end."""
    address = peer or "unknown"
    if proxies > 0 and forwarded_for:
        hops = [h.strip() for h in forwarded_for.split(",")]
        address = hops[-min(proxies, len(hops))]
    try:
        ip = ipaddress.ip_address(address)
    except ValueError:
        return address[:64]
    if ip.version == 6:  # one home usually owns a whole /64
        return str(ipaddress.ip_network((ip, 64), strict=False))
    return str(ip)
