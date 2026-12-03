"""Probe common HTTPS sites from a LAN client without a proxy."""
import ssl
import time
import urllib.error
import urllib.request

sites = [
    "https://example.com",
    "https://www.google.com",
    "https://www.youtube.com",
    "https://discord.com",
]
opener = urllib.request.build_opener(
    urllib.request.ProxyHandler({}),
    urllib.request.HTTPSHandler(context=ssl._create_unverified_context()),
)
for site in sites:
    started = time.monotonic()
    try:
        with opener.open(site, timeout=8) as response:
            result = f"HTTP {response.status}"
    except urllib.error.HTTPError as error:
        result = f"HTTP {error.code}"
    except Exception as error:
        result = f"FAILED {type(error).__name__}: {error}"
    print(f"{site}: {result} ({time.monotonic() - started:.1f}s)")
