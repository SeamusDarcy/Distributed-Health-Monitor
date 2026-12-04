# Distributed Health Monitor

## Deploy

The system runs on three machines joined by Tailscale: a Raspberry Pi 4 on Ubuntu Server 26.04 LTS (64-bit), a desktop on Fedora and a laptop on Fedora.

| Machine | Runs |
|---|---|
| `pi` | collector, agent, Docker Compose services (Grafana, Prometheus, Caddy, Pi-hole), restic backup timer |
| `desktop` | agent, SSH server, restic repository |
| `laptop` | agent, watchdog |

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

Ubuntu's own DNS stub listens on port 53, which Pi-hole needs. Turn the stub off and point the Pi at the real resolver:

```sh
sudo mkdir -p /etc/systemd/resolved.conf.d
printf '[Resolve]\nDNSStubListener=no\n' | sudo tee /etc/systemd/resolved.conf.d/pihole.conf
sudo ln -sf /run/systemd/resolve/resolv.conf /etc/resolv.conf
sudo systemctl restart systemd-resolved
```

Then start the services from the repository folder:

```sh
echo 'GF_SECURITY_ADMIN_PASSWORD=<a password>' > .env
sudo docker compose up -d
```

Docker restarts them at boot.

### 5. Pi: collector

```sh
sudo cp systemd/config.json.example /etc/dhm/config.json
sudoedit /etc/dhm/config.json      # set ntfy.topic to your private topic
sudo systemctl enable --now dhm-collector
```

The collector refuses to start until `ntfy.topic` is set. Subscribe to the same topic in the ntfy phone app.

### 6. Laptop: watchdog

```sh
sudo cp systemd/watchdog.env.example /etc/dhm/watchdog.env
sudoedit /etc/dhm/watchdog.env     # DHM_NTFY_TOPIC=the same topic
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
```

Keep a copy of `/etc/dhm/restic-password` off the Pi: without it the snapshots can't be restored.

### 8. Check

From the laptop:

```sh
dhmctl --collector=pi:50051 status
```

All three agents show UP and every service shows its last result. The dashboard is at <http://pi:3000>.
