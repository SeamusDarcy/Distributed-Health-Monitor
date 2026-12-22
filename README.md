# Distributed Health Monitor

A small monitoring system in C++20 for three home machines: a Raspberry Pi 4, a desktop and a laptop, on a phone hotspot.

- An **agent** on each machine sends a health report (CPU, memory, disk, uptime, and temperature where there is a sensor) every 10 seconds over gRPC.
- The **collector** on the Pi tracks each agent as UNKNOWN, UP or DOWN, and checks the services: Grafana, Caddy and the Pi-hole web UI over HTTP, Pi-hole DNS, SSH on each machine, and the nightly restic backup.
- It keeps an SLO and error budget per service, alerts on fast and slow error-budget burn with the multi-window rules of Google's SRE Workbook, and sends one ntfy alert per incident to a phone, then a resolved message.
- It exports everything as Prometheus metrics, shown on a Grafana dashboard.
- A **watchdog** on the laptop checks the collector itself, and alerts directly when the collector is down.
- `dhmctl status` prints every agent and service in the terminal.
- It is tested by breaking it: failure tests on the real machines found three design problems, and a real, unplanned outage that the monitor missed led to a second postmortem and a fix proven by re-running the outage.

## Start here

- [Design and trade-offs](#design-and-trade-offs): the main decisions and what each one costs
- [SLOs and alerting](#slos-and-alerting): when an incident opens, and the error-budget burn alerts
- [Postmortem: wrong clock at boot](#postmortem-empty-dashboard-after-the-pi-booted-with-a-wrong-clock): a real outage the monitor missed, as its Grafana check passed while the dashboard was empty, and the fix proven by re-running it
- [Failure tests](#failure-tests): outages caused on purpose on the three machines, the alerts they sent and what they found
- [Postmortem: repeated alerts](#postmortem-repeated-alerts-after-a-collector-restart): a bug the failure tests found, and its fix
- [Testing](#testing): what the 167 test cases cover

## Architecture

![Architecture: agents on the laptop, desktop and Pi report to the collector on the Pi](docs/architecture.svg)

The machines reach each other by their Tailscale hostnames. Every address is a flag or config value, so the same binaries also run on one machine on localhost.

| Port | Service |
|---|---|
| 50051 | collector gRPC |
| 9400 | collector metrics |
| 9090 | Prometheus |
| 3000 | Grafana |
| 80 / 443 | Caddy |
| 53 | Pi-hole DNS |
| 8080 | Pi-hole web UI |

## Dashboard and alerts

The Grafana dashboard on the three machines, from 20:40 to 23:30 on the evening of the failure tests. The disk spike at 21:20 is the full disk test, the gaps in the laptop's and desktop's lines at 21:33 and 21:40 are the laptop and hotspot tests, and the steps in Grafana's error budget and its 1 h burn rate crossing the 14.4 line come from the restarts of the [wrong-clock](#postmortem-empty-dashboard-after-the-pi-booted-with-a-wrong-clock) fix and its re-runs:

![Grafana dashboard for the pi, desktop and laptop: counts, machine, service and incident tables, CPU, memory, disk and temperature graphs, error budget and burn rate per service](docs/dashboard.png)

Alerts on the phone in the ntfy app, from the first evening on the three machines. Each incident sends one `[DOWN]` and one `[RESOLVED]` with how long it lasted:

<img src="docs/alerts.png" alt="ntfy alerts on a phone: DOWN and RESOLVED messages for desktop, backup, desktop-ssh and laptop-ssh" width="300">

## Design and trade-offs

- **Agents push reports over gRPC, and Prometheus only scrapes the collector.** Prometheus with node_exporter would give machine metrics with no code, but the collector has to own liveness, buffering through outages and incidents itself.
- **The programs are light enough to run beside a machine's normal work.** Measured on the three machines after about 30 minutes running: the collector used 43 MB of memory on the Pi, each agent 20 to 31 MB and the watchdog 30 MB, and none averaged more than 0.3% of one CPU.
- **The collector core is a plain class that takes events with the time passed in.** Reports, check results and clock ticks go in, and status and alerts come out, so every rule is tested with chosen times and no sleeps.
- **An agent keeps up to 30 unsent reports and retries with backoff.** Reports from a short outage arrive late but in order. After a long outage only the newest 30 arrive, which keeps memory fixed.
- **An agent is DOWN after 3 missed intervals and UP again after 2 on-time reports.** One late report on a busy hotspot doesn't alert, and a flapping machine doesn't alert again and again.
- **One incident rule everywhere: open after 3 failures in a row, resolve after 2 successes.** The collector and the watchdog share it, and a service that keeps failing sends one alert, not one per check.
- **A service outage alerts 60 to 90 s after it starts.** Services are checked every 30 s, and an incident opens on the third failure in a row, so stopping Pi-hole alerted after 79 s. Alerting on the first failure would page for a single dropped check over the hotspot. Checking more often is the way to detect faster.
- **A burn alert needs a long and a short window to agree.** The long window (1 h or 6 h) decides whether enough of the budget has gone to be worth an alert, and the short one (5 or 30 minutes) lets it resolve within minutes of a recovery instead of when the failures leave the long window. The cost is a second window to explain, and a machine that is often off, like the laptop, opens a slow burn alert next to its `[DOWN]`.
- **SLO history is kept in memory in one-minute buckets and saved to one JSON file, with the open incidents.** A database would add a service to run and back up. The cost is that the history lives on the Pi only. Saving the incidents means a restarted collector doesn't alert again for an outage it already reported, though a crash loses the last 60 s of changes: an incident opened in that time alerts again, and one resolved in that time sends a second resolved message.
- **There is one collector.** If it dies, nothing checks the services, so the watchdog on another machine watches it and alerts directly.
- **A check tests what users depend on, not that a process answers.** The Grafana check asks Grafana whether its Prometheus data source works, since `/api/health` passed through the whole [wrong-clock outage](#postmortem-empty-dashboard-after-the-pi-booted-with-a-wrong-clock). The cost is a read-only Grafana token for the collector to keep.
- **Docker and the collector wait for a synced clock at boot.** The Pi has no battery-backed clock and boots 57 days behind, and Grafana rejects its plugins with a wrong clock. The cost is a start about 49 s after boot instead of 15 to 35 s, and about 3 minutes late if there is no network at boot.
- **Security comes from Tailscale.** gRPC runs without TLS or logins, which is only safe because the ports are reached over the private tailnet. On the Pi, the collector runs as its own sandboxed user, and its config and the Grafana token are readable only by root and that user, as the config holds the ntfy topic, which works like a password.
- **CMake uses the system packages, and Bazel uses pinned copies.** CMake builds quickly on each machine, downloading only prometheus-cpp, which has no package. Bazel builds the same versions everywhere, at the cost of compiling gRPC from source once.
- **Alerts go to ntfy.** An alert is one HTTP POST with a priority, and the phone app needs no account.

## SLOs and alerting

Each service has an SLO target: the share of its checks that should pass over the SLO window, 30 days by default. The error budget is the number of failed checks the target allows in that window. For `pihole-dns` at 99.5%, checked every 30 s, the window holds 86,400 checks and the budget is 432 failed checks.

Three rules open an incident. Each incident sends one `[DOWN]` alert and one `[RESOLVED]` alert:

| Rule | Opens when | Resolves when | Catches |
|---|---|---|---|
| Incident | 3 checks in a row fail | 2 checks in a row pass | a service that is down |
| Fast burn | the failures in the last hour reach 2% of the window's budget, and the burn rate over the last 5 minutes is at least 14.4 | either window drops below its line | a service that would use up its 30-day budget in about 2 days |
| Slow burn | the failures in the last 6 hours reach 5% of the budget, and the burn rate over the last 30 minutes is at least 6 | either window drops below its line | a service that would use it up in 5 days |

The two burn rules are the paging rules of the multi-window, multi-burn-rate alerts in Google's SRE Workbook. They also catch a service that fails often but never 3 times in a row, and so never opens an incident. The long window decides whether enough of the budget has gone to be worth an alert. The short window checks that the service is still failing, so the alert resolves within minutes of a recovery, not when the failures leave the long window. A short window is never shorter than 2 check intervals, so the 5-minute backup check always has a result in it. Every window is counted in the one-minute buckets the SLO history is kept in, so the 5-minute window holds between 4 and 5 minutes of results, and the 30-minute window between 29 and 30.

For `pihole-dns` the fast burn line is 9 failed checks in an hour (2% of 432 is 8.64), and the slow burn line is 22 in 6 hours (21.6).

The burn rate is the failure ratio over a window divided by the ratio the target allows, so 1 means the service is using its budget exactly as fast as the target allows, and 10 means ten times faster. The uptime, budget left and the 1 h and 6 h burn rates of every service are on the dashboard, in `dhmctl status` and in the metrics.

A rule with burn rate R can only fire when R × (1 − target) is at most 1, as at most every check can fail. So the fast burn covers targets of 93.1% and up, and the slow burn 83.3% and up. Every service in the config is covered: the 99% and 99.5% services, desktop SSH and the backup check (95%) by both rules, and laptop SSH (90%) by the slow burn. The single rule these replaced, 10% of the budget in an hour, needed a target of at least 98.6% and missed all three. The laptop is often off, so a `laptop-ssh slow burn` alert opens next to its `[DOWN]` when it has been off for about 3.6 of the last 6 hours.

## Failure tests

Run on the three machines. Times are from the ntfy topic's message log and the programs' logs.

### Stop the Pi-hole container

`sudo docker stop dhm-pihole-1` on the Pi at 22:51:16.

- The DNS check got `Connection refused` and the web UI check could not connect to port 8080.
- After 3 failed checks, `[DOWN] pihole-dns` and `[DOWN] pihole-web` arrived at 22:52:35, 79 s after the stop. `dhmctl status` showed both as failed with an open incident.
- `docker start` at 22:52:43 brought `[RESOLVED] pihole-dns` and `[RESOLVED] pihole-web` at 22:53:35, each "Lasted 1m".

### Kill the collector

First with `sudo systemctl kill -s KILL dhm-collector` on the Pi at 22:53:51. systemd started it again at 22:53:55, within one watchdog interval, so the watchdog sent nothing.

Then with `sudo systemctl stop dhm-collector` at 22:56:14, so it stayed down:

- The watchdog on the laptop failed to reach it 3 times, every 30 s, and sent `[DOWN] collector` with `Connection refused` at 22:57:44, 90 s after the stop.
- `systemctl start` at 22:57:48 brought `[RESOLVED] collector`, "Lasted 1m", at 22:58:44.

The desktop's SSH check was already failing, and each collector start sent `[DOWN] desktop-ssh` again. The [postmortem](#postmortem-repeated-alerts-after-a-collector-restart) covers the cause and the fix.

### Send a malformed report

Two reports sent at 22:59:38 straight to the collector's `Report` RPC, one with an empty agent name and one from `laptop` with disk at 150%:

- Both got `INVALID_ARGUMENT`: `agent_name: must not be empty` and `disk_used_percent: 150 is outside 0 to 100`.
- The collector logged each one as a `rejected report` warning and kept running. The laptop's next real report was accepted 2 s later.
- `dhm_rejected_reports_total` went up by 1 for `empty_name` and 1 for `disk_used_percent`, which the dashboard's rejected reports panel draws. A rejected report sends no alert.

### Fill the desktop's disk

`fallocate` made a 743 GB file on the desktop at 21:19:52, taking its disk to 92%.

- After 3 reports at or above 90%, `[DOWN] desktop disk` with "disk 91.999% used" arrived at 21:20:15, 23 s later.
- The file was deleted at 21:20:20. After 2 reports below 85%, `[RESOLVED] desktop disk`, "Lasted 20s", arrived at 21:20:34.

### Cut the laptop off the network

The laptop's Wi-Fi was turned off for about 2.5 minutes. Its last report reached the collector at 21:33:20.

- `[DOWN] laptop` with "no report for 30s" arrived at 21:33:51, and `[DOWN] laptop-ssh` at 21:34:58, after 3 failed checks.
- Meanwhile the agent kept retrying report 90. When the Wi-Fi came back, the 15 reports it had buffered (90 to 104) were all accepted at 21:35:59, in order, and `[RESOLVED] laptop` arrived the same second. `[RESOLVED] laptop-ssh` followed at 21:36:53.

The watchdog runs on the laptop, so it lost the collector too. At 21:34:43 it tried to send `[DOWN] collector`, could not reach ntfy, and gave up after its retries at 21:35:19. Once the network was back, its `[RESOLVED] collector` reached the phone at 21:36:41 on its own, for a collector that had never been down. From the laptop, "the collector is gone" and "I am offline" look the same.

### Turn off the hotspot

The three machines share a phone hotspot, so turning it off cut every machine off from the others and from ntfy. The laptop's and desktop's last reports before the cut arrived at 21:39:43.

- The collector marked the laptop DOWN at 21:40:13 and the desktop at 21:40:18. The Pi's own agent reports over localhost and stayed UP.
- Every alert failed to reach ntfy. The collector sends alerts one at a time and gives up on each after about 42 s of retries, so `[DOWN] laptop`, `[DOWN] desktop` and `[DOWN] desktop-ssh` were each given up in turn, the last at 21:42:23.
- When the hotspot came back, `[DOWN] laptop-ssh`, next in the queue, got through at 21:42:35, 9 s before `[RESOLVED] laptop` at 21:42:44. The laptop's 18 buffered reports (128 to 145) were accepted in order in that second.
- The desktop did not rejoin the hotspot by itself and was reconnected by hand. Its 25 buffered reports (154 to 178) were accepted in order at 21:43:54. `[RESOLVED] desktop-ssh` arrived at 21:43:53 and `[RESOLVED] desktop`, "Lasted 3m39s", at 21:43:54.
- The watchdog's `[DOWN] collector` was given up at 21:41:49, and `[RESOLVED] collector` arrived alone at 21:43:11, as in the laptop test.

So no report was lost in the cut, but most of its alerts were: the phone got 1 of the 5 `[DOWN]` alerts, and that one after the network was already back. An alert that can't be sent should not hold up the ones behind it, and alerts still unsent when the network returns need resending or merging into one summary.

### Burn alerts on one machine

Run on the laptop, with the collector checking one TCP service, `flaky`, on a local port nothing listened on: a 95% target over a 24 h window, so a budget of 144 failed checks, a fast burn line of 2.88 and a slow burn line of 7.2. Times are from the ntfy topic's message log, counted from the collector start.

- `[DOWN] flaky` and `[DOWN] flaky fast burn` arrived at 61 s, after 3 failed checks, and `[DOWN] flaky slow burn` at 211 s, after 8. The metrics and `dhmctl status` showed a burn rate of 20 for both the 1 h and 6 h windows, the most a 95% target allows.
- At 270 s a listener was started on the port, so the checks passed again with 10 failures recorded.
- `[RESOLVED] flaky` arrived 61 s later and `[RESOLVED] flaky fast burn` 91 s later, as the 5-minute window dropped below its line.
- `[RESOLVED] flaky slow burn` arrived 721 s later, when passes outnumbered the failures in its 30-minute window enough to drop below a burn rate of 6. All 10 failures were still inside the 1 h and 6 h windows, so without the short windows both alerts would have stayed open for up to an hour and 6 hours.

## Postmortem: repeated alerts after a collector restart

Found by the failure tests. Times are from the ntfy topic's message log.

**Impact.** Each collector start sent `[DOWN] desktop-ssh` again for an outage that was already reported and still open. It happened twice. No outage was missed, but a repeated alert reads as a new outage, and alerts that repeat teach people to ignore them.

**Timeline**

| Time | Event |
|---|---|
| 22:53:51 | Collector killed with SIGKILL. systemd started it again at 22:53:55. |
| about a minute later | `[DOWN] desktop-ssh` sent again |
| 22:56:14 | Collector stopped |
| 22:57:48 | Collector started |
| about a minute later | `[DOWN] desktop-ssh` sent again |
| 23:15:12 | Restart with the fix: no alert in the next 150 s, and `dhmctl status` still showed the incident open |

**Root cause.** The collector saved its SLO history to disk but kept its open incidents only in memory. After a start, every incident rule began again from OK, so the SSH check, still failing, opened a new incident on its third failure and alerted.

**Fix.** The collector now saves its open incidents, with the time each opened, in the same file as the SLO history, and reopens them on start without an alert. When the service recovers, the `[RESOLVED]` alert counts the outage from when it first opened. A saved incident for a service no longer in the config is dropped.

**What is left.** The file is saved every 60 s, so a crash loses up to a minute of changes: an incident opened in that time alerts again, and one resolved in that time sends a second resolved message.

**Lessons**

- A restart is a normal event, so any state that decides who gets alerted has to survive one.
- The bug needed a real restart while a service was already failing, which no unit test had set up. Tests for that case came with the fix.

## Postmortem: empty dashboard after the Pi booted with a wrong clock

Not caused on purpose: found on 8 Dec 2026 while taking dashboard screenshots. Times are UTC, from the Pi's journal and Grafana's log.

**Impact.** The Grafana dashboard showed "No data" on every panel for about 50 minutes. No data was lost: Prometheus kept scraping, and after the fix the dashboard showed history back to 21:13. No alert fired, because the collector's `grafana` check kept passing.

**Timeline**

| Time | Event |
|---|---|
| 21:11:46 | The Pi boots. It has no battery-backed clock, so it starts at 12 Oct 2026, 07:00 |
| about 21:12:21 | Docker starts Grafana 13.3.2, which rejects its Prometheus plugin: "plugin 'prometheus' has an invalid signature". Downloading it again fails, as TLS sees a certificate that is "not yet valid" |
| 21:12:34 | chrony reaches an NTP server and steps the clock forward 57.6 days, 48 s after boot |
| 21:12 to 22:01 | Dashboard empty. The `grafana` check, which calls `/api/health`, passes throughout |
| about 22:01 | Noticed in the browser. `/api/datasources/uid/prometheus/health` answers 404 "Plugin not registered" |
| 22:02:42 | Grafana restarted by hand, now with the right time. The dashboard shows data again |

**Root cause.** Docker and the collector started 15 to 35 s after boot, before chrony fixed the clock. Grafana checks plugin signatures against the current time, and with the clock 57 days behind it refused the Prometheus plugin and didn't try again once the time was right. The monitor missed it because the check tested that Grafana's web server answers, not that its data source works.

**Fix**

- **Docker and the collector wait for the clock.** `chrony-wait` is enabled and a drop-in orders both after `time-sync.target` (Deploy step 4). Re-run by rebooting the Pi, which again started 57.7 days behind: chrony stepped the clock 48.4 s after boot, and the collector and Docker started at 49.3 s, right after it. Grafana started with the right time and loaded every plugin.
- **They still start when the time never comes.** Re-run with `chrony-wait` made to never finish: it gave up 180 s after it began, and the collector and Docker started at once after that, about 3 minutes late.
- **The `grafana` check tests the data source.** It calls `/api/datasources/uid/prometheus/health` with a read-only Grafana token kept in its own file (`bearer_token_file`). That endpoint answered 404 during the outage while `/api/health` passed. Re-run with the clock right, by taking every copy of the Prometheus plugin away from Grafana (the installed one, and the older one bundled in the image, which Grafana falls back to): the data source answered the outage's 404 "Plugin not registered" while `/api/health` gave 200, and `[DOWN] grafana` with "status 404, expected 200 to 399" arrived 78 s after Grafana was restarted without the plugin. With the plugin back, `[RESOLVED] grafana` arrived 52 s after the data source answered 200 again.
- **The four images are pinned** to the versions that ran that day, so a pull can't bring in different Grafana behaviour.

**What is left.** With no network at boot, Docker and the collector start about 3 minutes late, with whatever clock the Pi has. Grafana still doesn't load the plugin again by itself once the clock is right: if a step ever comes after it starts, the outage now alerts, but a restart is still the fix.

**Lessons**

- Anything that checks certificates, signatures or time windows has to wait for a trusted clock, and this Pi boots with a wrong one every time.
- A health check should test what users depend on. "The process answers" isn't "the service works".

## Testing

167 GoogleTest cases in 18 files, plus a shell test for the backup script. They run with `ctest` or `bazelisk test //...`, as in [Build](#build).

- **Collector rules.** The collector core takes the time as an input, so agent states, incidents, fast and slow burn, the SLO numbers and incidents saved across a restart are tested at exact times, with no sleeps.
- **Config.** Each field and each kind of wrong value, so a bad file is refused at start with the field named.
- **Checks.** The HTTP, TCP, DNS and backup checks against local servers and files, including refused connections, timeouts and the HTTP check's bearer token from a file.
- **Agent.** The metric readers against sample `/proc` and `/sys` files, the report buffer and the retries.
- **Whole programs.** Smoke tests send real gRPC reports to a collector on a free port. Binary tests start the real collector and agent, and check that they refuse to start without a valid config or name. The watchdog tests run its alert rule against a collector that answers and one that doesn't.

## Next steps

- **Canary rollouts with automatic rollback.** A `dhmctl rollout` command would install a new agent version on one machine first, compare its rejected reports, missed reports, check failures and burn rate with the machines still on the old version, and promote the release or roll it back on its own.
- **Alerts that survive a network cut.** The hotspot test lost 4 of 5 `[DOWN]` alerts, as each failed alert blocks the queue for 42 s and is then dropped. The collector would keep unsent alerts, try them side by side, and send what is still open as one message when ntfy is back.
- **A watchdog that knows when it is the one cut off.** The watchdog would check it can reach another machine before blaming the collector, and send `[RESOLVED]` only after a `[DOWN]` that was delivered, so a laptop going offline doesn't later report a collector outage that never happened.
- **Agent liveness on a monotonic clock.** The collector times missed reports with the wall clock. The clock investigation found no damage from the Pi's 57-day step at boot, but a step landing between an agent's reports could still mark it DOWN by mistake. Measuring the gaps with a monotonic clock removes that.
- **A ticket tier for slow budget loss.** The SRE Workbook adds a third burn rule, 10% of the budget in 3 days, which raises a ticket instead of paging. It is left out because the project has no ticket queue, only phone alerts.

## Build

With CMake, using the system packages listed in step 2 of [Deploy](#deploy). prometheus-cpp has no Ubuntu or Fedora package, so CMake downloads a pinned copy of it while configuring:

```sh
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build --output-on-failure
```

With Bazel, which downloads its own pinned dependencies from the Bazel Central Registry. It needs a C++ compiler and Bazelisk, which downloads the Bazel version named in `.bazelversion`. On Fedora, install it with `sudo dnf install bazelisk`. Elsewhere, take a release from <https://github.com/bazelbuild/bazelisk/releases>.

```sh
bazelisk build //...
bazelisk test //...
```

The first Bazel build compiles gRPC, protobuf and Abseil from source and takes a while. `.bazelrc` limits it to 4 jobs and 40% of RAM.

Both builds make the same four programs: `dhm-collector`, `dhm-agent`, `dhm-watchdog` and `dhmctl`.

## Run on one machine

```sh
echo '{"agents": ["one", "two"], "services": [{"name": "ssh", "type": "tcp", "host": "localhost", "port": 22, "slo_target": 99}]}' > local.json
build/dhm-collector --config=local.json --slo_file=slo.json &
build/dhm-agent --name=one &
build/dhm-agent --name=two --interval=2s &
build/dhmctl status
```

Metrics are at <http://localhost:9400/metrics>. To run the Docker services on the same machine, start them with Pi-hole's DNS on another port, as port 53 is usually taken:

```sh
echo 'GF_SECURITY_ADMIN_PASSWORD=<a password>' > .env
PIHOLE_DNS_PORT=5354 docker compose up -d
```

## Config

The collector reads one JSON file, given with `--config`. [`systemd/config.json.example`](systemd/config.json.example) is the real three-machine config.

| Field | Meaning |
|---|---|
| `agents` | names of the agents that may report, required |
| `slo_window` | how far back the SLO numbers look, like `"24h"` or `"30d"`, default `"30d"` |
| `ntfy` | `url` and `topic` for alerts, left out to send none |
| `services` | the checks, each with a unique `name` of `a-z`, `0-9` and `-`, a `type` and an `slo_target` in percent |

Each service type has its own fields:

| Type | Fields |
|---|---|
| `http` | `url`, `expected_status` as `[min, max]`, default `[200, 399]`, and `bearer_token_file`, a file whose contents are sent as `Authorization: Bearer`, read on every check |
| `tcp` | `host` and `port` |
| `dns` | `host`, `port` and `query`, the name to look up |
| `backup` | `status_file`, written by `scripts/dhm-backup` |

Every service may also set `interval_s` (default 30) and `timeout_s` (default 5), both at least 0.001. The collector checks the whole file at start and names the first wrong field.

## Deploy

The system runs on three machines joined by Tailscale: a Raspberry Pi 4 on Ubuntu Server 26.10 (64-bit), a desktop on Fedora and a laptop on Fedora.

| Machine | Runs |
|---|---|
| `pi` | collector, agent, Docker Compose services (Grafana, Prometheus, Caddy, Pi-hole), restic backup timer |
| `desktop` | agent, SSH server, restic repository |
| `laptop` | agent, watchdog |

<details>
<summary>Deploy steps, from Tailscale to the final check</summary>

### 1. Tailscale, on every machine

Install Tailscale from <https://tailscale.com/download/linux>, then join the tailnet under the machine's own name:

```sh
sudo tailscale up --hostname=pi        # desktop / laptop on the other two
```

Turn on MagicDNS in the Tailscale admin console, so `pi`, `desktop` and `laptop` resolve on every machine. Check with `ping desktop` from the Pi.

### 2. Build and install

On the Pi (Ubuntu):

```sh
sudo apt install build-essential cmake ninja-build git libgrpc++-dev protobuf-compiler-grpc \
    libprotobuf-dev protobuf-compiler libabsl-dev libcurl4-openssl-dev nlohmann-json3-dev \
    libgtest-dev libgmock-dev restic docker.io docker-compose-v2 openssh-server
```

On the desktop and the laptop (Fedora):

```sh
sudo dnf install gcc-c++ cmake ninja-build git grpc-devel grpc-plugins protobuf-devel \
    protobuf-compiler abseil-cpp-devel libcurl-devel json-devel gtest-devel gmock-devel openssh-server
sudo systemctl enable --now sshd
```

Then on each machine:

```sh
git clone <this repository> dhm && cd dhm
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j2
sudo cmake --install build --component dhm
sudo mkdir -p /etc/dhm
sudo systemctl daemon-reload
```

`-j2` keeps the Pi's memory use low. The install puts the programs in `/usr/local/bin` and the systemd units in `/usr/local/lib/systemd/system`.

### 3. Agent, on every machine

```sh
sudo cp systemd/agent.env.example /etc/dhm/agent.env
sudoedit /etc/dhm/agent.env        # DHM_NAME=pi, desktop or laptop
sudo systemctl enable --now dhm-agent
```

### 4. Pi: Docker services

Ubuntu's own DNS stub listens on port 53, which Pi-hole needs. Turn the stub off, give the Pi a plain `/etc/resolv.conf`, and let Tailscale manage it, so `desktop` and `laptop` still resolve:

```sh
sudo mkdir -p /etc/systemd/resolved.conf.d
printf '[Resolve]\nDNSStubListener=no\n' | sudo tee /etc/systemd/resolved.conf.d/pihole.conf
sudo systemctl restart systemd-resolved
sudo rm /etc/resolv.conf
echo 'nameserver 1.1.1.1' | sudo tee /etc/resolv.conf
sudo systemctl restart tailscaled
cat /etc/resolv.conf    # should now name 100.100.100.100
ping -c 1 desktop
```

With a plain file Tailscale writes its own resolver, 100.100.100.100, into `/etc/resolv.conf`. It answers for the Tailscale hostnames and passes every other name on to 1.1.1.1.

The Pi has no battery-backed clock, so it boots with an old date until chrony gets the time over the network. Make Docker and the collector wait for that, so Grafana doesn't reject its plugins and the collector doesn't time its checks across a 2-month jump:

```sh
sudo systemctl enable chrony-wait
for unit in docker dhm-collector; do
    sudo install -D -m 644 systemd/wait-for-time-sync.conf /etc/systemd/system/$unit.service.d/wait-for-time-sync.conf
done
sudo systemctl daemon-reload
```

The drop-in uses `Wants=`, not `Requires=`, so they still start if the time never comes: with no network at boot, `chrony-wait` gives up after 180 s and Docker and the collector start about 3 minutes late, with whatever clock the Pi has.

Then start the services from the repository folder:

```sh
echo 'GF_SECURITY_ADMIN_PASSWORD=<a password>' > .env
sudo docker compose up -d
```

Docker restarts them at boot.

### 5. Pi: collector

The collector runs as its own system user. Its config holds the ntfy topic, which works like a password, so only root and that user can read it:

```sh
sudo useradd --system --no-create-home --shell /usr/sbin/nologin dhm-collector
sudo install -m 640 -o root -g dhm-collector systemd/config.json.example /etc/dhm/config.json
sudoedit /etc/dhm/config.json      # set ntfy.topic to your private topic
```

The `grafana` check asks Grafana whether its Prometheus data source works, which needs a login. From the repository folder, make a Viewer service account and a token for it through Grafana's API. The token goes straight into its own file and is never printed:

```sh
pass=$(sed -n 's/^GF_SECURITY_ADMIN_PASSWORD=//p' .env)
id=$(curl -s -u "admin:$pass" -H 'Content-Type: application/json' -d '{"name": "dhm-collector", "role": "Viewer"}' \
    http://localhost:3000/api/serviceaccounts | python3 -c 'import json, sys; print(json.load(sys.stdin)["id"])')
sudo install -m 640 -o root -g dhm-collector /dev/null /etc/dhm/grafana-token
curl -s -u "admin:$pass" -H 'Content-Type: application/json' -d '{"name": "dhm-collector"}' \
    "http://localhost:3000/api/serviceaccounts/$id/tokens" \
    | python3 -c 'import json, sys; print(json.load(sys.stdin)["key"])' | sudo tee /etc/dhm/grafana-token > /dev/null
unset pass
sudo systemctl enable --now dhm-collector
```

The collector refuses to start until `ntfy.topic` is set. Subscribe to the same topic in the ntfy phone app. After a new Grafana volume, run the Grafana steps again.

An older install ran the collector with `DynamicUser=yes`. systemd moves its `/var/lib/private/dhm` to `/var/lib/dhm` on the first start as `dhm-collector` but keeps the old owner, so the SLO file can't be saved until `sudo chown -R dhm-collector: /var/lib/dhm`.

### 6. Laptop: watchdog

```sh
sudo install -m 600 systemd/watchdog.env.example /etc/dhm/watchdog.env
sudoedit /etc/dhm/watchdog.env     # FLAGS_ntfy_topic=the same topic
sudo systemctl enable --now dhm-watchdog
```

### 7. Backup from the Pi to the desktop

On the desktop, make a user that owns the repository and accepts the Pi's key:

```sh
sudo useradd --system --create-home dhm-backup
sudo mkdir -p /srv/restic/dhm && sudo chown dhm-backup: /srv/restic/dhm
sudo -u dhm-backup mkdir -m 700 ~dhm-backup/.ssh
```

On the Pi, make the backup user and its key:

```sh
sudo useradd --system --create-home dhm-backup
sudo -u dhm-backup mkdir -m 700 ~dhm-backup/.ssh
sudo -u dhm-backup ssh-keygen -t ed25519 -N '' -f ~dhm-backup/.ssh/id_ed25519
sudo cat ~dhm-backup/.ssh/id_ed25519.pub
```

On the desktop, allow that key, pasting the line the last command printed:

```sh
echo '<the key line>' | sudo -u dhm-backup tee -a ~dhm-backup/.ssh/authorized_keys
sudo chmod 600 ~dhm-backup/.ssh/authorized_keys
```

Back on the Pi:

```sh
sudo -u dhm-backup ssh dhm-backup@desktop true   # accept the desktop's host key
sudo mkdir -p /srv/dhm
head -c 32 /dev/urandom | base64 | sudo tee /etc/dhm/restic-password > /dev/null
sudo chown dhm-backup: /etc/dhm/restic-password && sudo chmod 0600 /etc/dhm/restic-password
sudo cp systemd/backup.env.example /etc/dhm/backup.env
sudo -u dhm-backup restic --repo sftp:dhm-backup@desktop:/srv/restic/dhm \
    --password-file /etc/dhm/restic-password init
sudo systemctl enable --now dhm-backup.timer
sudo systemctl start dhm-backup    # first run now, so the backup check has a result
```

Put the files to back up in `/srv/dhm`. The timer backs that folder up every night at 02:00.

Keep a copy of `/etc/dhm/restic-password` off the Pi: without it the snapshots can't be restored.

### 8. Check

From the laptop:

```sh
dhmctl status --collector=pi:50051
```

All three agents show UP and every service shows its last result. The dashboard is at <http://pi:3000>.

</details>
