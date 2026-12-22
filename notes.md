## Design changes
- Bad temperature sensor -> temperature is left out instead of dropping the whole report, so CPU, memory and disk still get sent, downside is a broken sensor looks the same as no sensor 
- Interval check -> moved into IsValidInterval so tests can check the 1s and 5m limits without running the agent 
- Fixture folders -> each test gets its own empty folder, so old files or another test can't change the result 
- Shared test helpers -> fixtures.h has the code for making fake files, used by both reader and report tests 
- Merged tests -> two report tests ran the same code, so now they're one 
- now to current -> renamed in the CPU reader, now means the time everywhere else 
- Report timing -> the agent core now times reports from the time passed in instead of sleep_until and steady_clock, so tests can pick the times 
- Clock changes -> if the computer's clock jumps, the core sends one report and starts the schedule again, so it doesn't send a burst or go quiet, for example when the laptop wakes from sleep and its clock jumps forward 
- SendReport -> moved into GrpcTransport, so the core can use a fake one in tests 
- Report fixtures -> moved into fixtures.h, the agent core tests need them too 
- Sender thread -> the core's Tick was split into SampleTick and SendTick, because a send can block for 2s or longer when emptying the buffer 
- Dropped while sending -> a report is only removed if it's still at the front, as a full buffer may have dropped it during the send, and removing anyway would lose the next one 
- Retry wait -> now starts after a send has failed instead of when it began, because a frozen collector takes 2s to fail, which used up the short waits so retries had no pause 
- Reconnect wait -> capped at the interval, because after a 90s outage the first report took 47s to arrive while gRPC waited to reconnect, now it takes about 5s 
- DNS check against a stopped Pi-hole -> expected a timeout, but with Pi-hole stopped on the laptop the check failed at once with Connection refused, because the closed port sends back an error, a timeout only happens when packets are dropped, so the DNS notes and the ticket check now say Connection refused 
- GetStatus time -> GetStatus now takes the time, because uptime, budget and burn rate depend on which buckets are still inside the window, so tests can pick it 
- Fast burn rounding -> a tiny margin is allowed on the fast and slow burn lines and their burn rates, because a target like 99.8 has no exact binary form and the line comes out a hair above a whole number, so one more failure would be needed 
- Uptime table -> both queries are now max by (service), because on the laptop the Target column showed empty, as each metric's own name kept its numbers on separate rows from the other's 
- Install component -> only our files are installed, because a plain cmake --install also copied the downloaded prometheus-cpp headers and libraries
- Status call -> the watchdog is now given the function that calls the collector, so the test can use a fake one
- Bazel limits -> the Bazel build now runs at most 4 jobs and uses at most 40% of RAM, because the first unlimited build on the laptop ran about 20 compile jobs at once, filled RAM and swap, and reached 97°C
- Abseil includes -> now written with quotes, because the first Bazel build on the laptop compiled against Fedora's system Abseil headers and the tests then failed to link with undefined NotFoundError
- System DNS lookup -> the agent, watchdog and dhmctl now set GRPC_DNS_RESOLVER=native, because on the laptop gRPC's own lookup of the Tailscale name pi took 0.8 to 3 seconds and the watchdog's status call failed with Deadline Exceeded
- Dashboard layout -> the top of the dashboard is now three counts and three tables instead of one coloured box per service, machine and incident, so the whole state reads at a glance
- Machines table -> both queries are now max by (agent), because on the Pi's dashboard each machine showed twice, its state on one row and its uptime on another, as the different metric names stopped the merge joining them
- Saved incidents -> open incidents are now saved in the SLO file and reopened on start without an alert, because each collector restart on the Pi sent [DOWN] desktop-ssh again about 66 s later while the desktop was still off
- Fast burn rule -> now opens at 2% of the budget in the last hour while the last 5 minutes burn at 14.4 or more, instead of at 10% in the last hour, because the 10% line can only be reached for targets above about 98.6%, so the 95% and 90% services were never covered
- Burn rate metric -> dhm_slo_burn_rate_1h is now dhm_slo_burn_rate with a window label of 1h or 6h, because there are two windows now and one name with a label lets one dashboard query draw both
- Burn rate panel -> its axis is now a fixed symlog scale from -2 to 250, the 1h lines are drawn thicker and it has a description, because Grafana sizes the axis from the data alone, so the dashed alert lines could fall off it, a line at 0 lay half cut off on the bottom edge, and a 99.5% service at 200 squashed both alert lines together at the bottom
- Static collector user -> the collector now runs as the system user dhm-collector instead of a DynamicUser, because a DynamicUser's group only exists while the service runs, so chown root:dhm-collector on /etc/dhm/config.json fails while it's stopped, and on the Pi systemd moved the old SLO folder over but left it owned by 65534, so the first save failed with could not write /var/lib/dhm/slo.json.tmp until it was chowned
- Boot order -> Docker and the collector now wait for time-sync.target, because on 8 Dec the Pi booted believing it was 12 Oct, Docker started Grafana before chrony fixed the clock, Grafana rejected its Prometheus plugin's signature as invalid, and the dashboard stayed empty for about 50 minutes until Grafana was restarted by hand
- Grafana check -> now calls /api/datasources/uid/prometheus/health with a token instead of /api/health, because during the 8 Dec incident /api/health kept passing while the data source answered 404 Plugin not registered and every panel showed No data
- Collector sandboxing -> ProtectSystem=strict, ProtectHome=read-only, PrivateTmp and RemoveIPC are now set in the collector's unit, because the spec review of the static user change found that dropping DynamicUser had silently dropped these protections it brought with it, on the service that reads the ntfy topic and the Grafana token
- TCP timeout message -> now names the timeout from the config instead of the time that was left for that address, because on the laptop a check of localhost, which has two addresses, with a 1s timeout failed with timed out after 12.998us
- Smallest interval and timeout -> the config now refuses less than 1ms, because they are cut to whole milliseconds and libcurl reads 0 as no limit, so on the laptop an HTTP check with a 0.5ms timeout against a server that never answers had no result after 6s and kept its worker busy
- Backup in the future -> now fails the backup check, because a negative age counted as under 25 hours, so on the laptop a status file dated 57 days ahead passed, and a Pi whose clock is behind would see an old backup as fresh
- Port check -> the range is now checked before the port is turned into a whole number, because the sanitizer run on the laptop reported that 1e300 doesn't fit in an int, which C++ leaves undefined
- Watchdog topic -> now read from the environment and its file is only readable by root, because on the laptop /etc/dhm/watchdog.env could be read by every user, and the topic was on the command line, which every user can see in ps

## Compose security
- Metrics and Prometheus -> neither asks for a login, so anyone on the LAN can read the machine and service names and numbers, the router must have no port forward for 9400 or 9090 
- Open resolver -> a DNS server that answers anyone who asks, including the internet, which can be abused to attack others, Pi-hole listens on all interfaces so the other machines on the LAN can use it 
- Listening mode ALL -> Pi-hole setting FTLCONF_dns_listeningMode that answers on every interface, kept because LOCAL would stop the laptop and desktop using the Pi 
- Choice for Pi-hole -> leave it open to the LAN and keep port 53 off the internet, as the only safe fix that still works for the other machines is binding to the Pi's LAN address, which is an extra setting to keep up to date 
- Must stay true for Pi-hole -> the router has no port forward for 53 (UDP or TCP) or 8080, everything on the LAN is trusted, and the Pi has no way in from outside over IPv6 
- Default Grafana login -> a fresh Grafana accepts admin with the password admin until someone changes it, so anyone on the LAN could sign in 
- Choice for Grafana -> the password is set from an untracked .env file with GF_SECURITY_ADMIN_PASSWORD, so it is done once and never committed 
- Must be done for Grafana -> keep .env out of git, and don't run Grafana on the Pi or on a network others use with a volume made before the password was set 

# Notes

## Proto
- Proto -> file for agents and collectors with rules on how to communicate 
- Service -> list of things one program can ask another to do 
- RPC -> Remote Procedure Call, like calling a method, but it runs in the other program 
- HealthReport -> message the agent sends to the collector 
- optional -> lets us check if a value was sent at all, by default no value get set as 0 which can be differentiated from a value 0
- Empty Message -> every RPC needs a message, even if it has no fields
- ReportAck -> collector's reply to a report, blank just an acknowledgment 
- StatusRequest -> asks for the status of everything, so don't need to specify anything 
- ClusterStatus -> reply to getStatus 
- repeated -> makes a field a list with 0 or more items 

## Collector
- Header (.h) -> file other files can pull in with #include, so the test can use the class too 
- #pragma once -> stops a header being included twice in the same file 
- MonitorService -> our class that says what the collector does when a request comes in, built on the class generated from the proto 
- final -> nothing can build on our class 
- override -> replaces the base class's function, compiler gives an error if it doesn't match the original 
- Pointer (*) -> points to something, like the incoming report, use -> to read from it 
- const -> can only read it, not change it 
- ? : -> short if/else, used to print n/a when an optional value wasn't sent instead of 0 
- LOG(INFO) -> prints a message with the time, file and line 
- grpc::Status::OK -> says the request worked, gRPC then sends back the ReportAck 
- Flag -> setting passed when starting the program, like --listen 
- 0.0.0.0 -> accept connections on every network interface, so other machines can reach the collector 
- ServerBuilder -> sets up the address and service, BuildAndStart then starts the server 
- Insecure credentials -> no encryption, because we rely on Tailscale's private network 
- Port sharing -> on Linux gRPC lets two servers use the same port by default, turned off so a second collector fails to start 
- server->Wait() -> keeps the program running, without it main would end straight away 
- Linking -> #include lets the code see what a library offers, linking adds the library's compiled code to the program 

## Agent
- Channel -> the connection to the collector, only connects once something is sent 
- Stub -> object generated from the proto, calling a method on it runs that method in the collector 
- ClientContext -> settings for one request, like the deadline, need a new one for each request 
- Deadline -> time the request has to finish by, set to 2s so the agent can't get stuck waiting on the collector 
- UNAVAILABLE -> couldn't connect, like when the collector isn't running 
- DEADLINE_EXCEEDED -> no reply in time, like when the collector is frozen 
- absl::Status -> says if something worked, and if not why, used for errors instead of exceptions 
- static_cast -> converts a value from one type to another, here gRPC's error code to Abseil's 
- inline -> lets a function be written in a header that more than one file includes 
- & -> reference, lets a function use the original without making a copy 
- * before a pointer -> gets the thing it points to, like *stub 
- auto -> compiler works out the type for us 
- std::cout and std::cerr -> print normal messages and error messages 
- Exit code -> number a program returns when it ends, 0 means it worked and anything else means it failed 

## Smoke test
- Smoke test -> quick test that checks the main parts work together, here a report going from agent to collector 
- GoogleTest -> library we use to write and run tests 
- TEST -> makes one test, takes a group name and a test name 
- ASSERT -> if it fails the test stops there, used when the rest can't work without it 
- EXPECT -> if it fails the test carries on, so we see every failure 
- Port 0 -> asks for any free port, so the test doesn't clash with a running collector 
- Log sink -> gets every log message, used so the test can check what the collector received 
- std::vector -> list that grows as you add to it 
- CTest -> CMake's tool that runs all the tests 

## Metric readers
- /proc and /sys -> folders where Linux shows live info about the machine as files, like uptime and CPU counters 
- Root path -> folder the readers start from, / on a real machine, tests give a folder of fake files instead 
- Fixture -> fake file made for a test, so we know exactly what the reader should get 
- .h and .cpp -> .h says what a function looks like, .cpp has the code that does the work 
- Library -> compiled code that isn't a program on its own, both the agent and the tests can link it 
- std::filesystem::path -> type for file paths, / joins two paths together 
- std::ifstream -> opens a file for reading, ! on it is true if it couldn't open 
- std::ostringstream -> builds up a string in memory, used to read the whole file into one string 
- absl::StatusOr -> holds either a value or the error saying why there isn't one, use * to get the value 
- NotFound -> error code for something that isn't there, like a missing file 

## CPU reader
- /proc/stat -> file with counters of how long the CPU has spent on each kind of work since the machine started 
- Busy and idle -> idle is time doing nothing, including iowait which is waiting on the disk, busy is the rest 
- Sample -> one reading of the counters, CPU % is the change in busy ÷ the change in total between two samples 
- Guest time -> time spent running virtual machines, already counted in user so we skip it 
- class -> groups data with the functions that use it, here the reader has to remember the last sample 
- public and private -> public can be used from outside the class, private only from inside it 
- struct -> like a class but everything is public by default, used to group a few values together 
- Constructor -> function that runs when an object is made, here it saves the root path 
- explicit -> stops C++ turning a path into a CpuReader by accident 
- name_ -> the _ at the end shows it's a variable that belongs to the class 
- std::move -> hands a value over instead of copying it 
- std::optional -> holds a value or nothing, std::nullopt means nothing 
- std::int64_t -> whole number that is always 64 bits, big enough for the counters 
- std::istringstream -> reads values out of a string one at a time with >> 
- std::exchange -> puts in a new value and gives back the old one 
- std::clamp -> keeps a number between a lowest and highest value 
- InvalidArgument -> error code for data that isn't what we expected 

## Memory reader
- /proc/meminfo -> file listing how much memory the machine has and how it's being used 
- MemTotal -> all the memory the machine has 
- MemAvailable -> memory programs could still get, including cache Linux can free up, so we use it instead of MemFree 
- MemFree -> memory not used for anything at all, it looks low even when there's plenty available 
- std::getline -> reads text one line at a time 
- continue -> skips to the next time round the loop, here for lines that don't fit 

## Disk reader
- statvfs -> Linux function that gives the size and free space of the disk holding a path 
- System call -> asking the operating system for something, so there's no file to fake, the sum is a separate function we can test 
- Block -> fixed size chunk of a disk, statvfs counts space in blocks 
- Reserved blocks -> free space only root can use, left out so our number matches df 
- df -> command that shows how full each disk is 
- struct statvfs -> struct that statvfs fills in, {} sets everything in it to 0 
- c_str() -> gives the plain C style string that older functions expect 
- errno -> number saying why the last system call failed 
- absl::ErrnoToStatus -> turns errno into an absl::Status, a missing path becomes NotFound 

## Uptime reader
- Uptime -> how long the machine has been running since it last started 
- /proc/uptime -> file with two numbers in seconds, the uptime and then the idle time of all cores added up 
- Truncating -> turning a decimal into a whole number drops the part after the point, it doesn't round 

## Temperature reader
- Thermal zone -> a temperature sensor Linux shows as a folder in /sys/class/thermal, thermal_zone0 is the first 
- Millidegrees -> thousandths of a degree, so 48312 means 48.312°C 

## Report builder
- Report builder -> reads every metric and puts them into one HealthReport, it keeps the CPU reader so it remembers the last sample 
- Interval -> time between reports, set with --interval, has to be from 1s to 5m 
- Send time -> when the report was made, stored as milliseconds since 1970 (Unix time) 
- Passing in now -> the builder is given the time instead of reading the clock, so tests can pick any time 
- Initializer list -> the part after : in a constructor, sets up the class's variables before the constructor body runs 
- absl::Duration -> type for a length of time, flags can read it from text like 10s 
- absl::Time -> type for a point in time, absl::Now() gives the current one 
- while (true) -> loop that never ends, the agent runs until it's stopped, like with Ctrl+C 
- ++seq -> adds 1 to seq and then uses the new value, so reports are numbered from 1 
- -> and ** -> -> reaches into what a StatusOr or optional holds, ** gets the value from an optional inside a StatusOr 
- std::endl -> new line that also prints straight away instead of waiting 

## Agent binary test
- Binary test -> runs the built program like we would from the terminal, used here because the --name check is in main 
- popen -> runs a command and lets us read what it prints, pclose waits for it to finish and gives its status 
- 2>&1 -> sends error messages to the same place as normal messages 
- WIFEXITED and WEXITSTATUS -> check the program ended normally and get its exit code from the status 
- Compile definition -> value CMake passes into the code while building, here the path to the agent 
- add_dependencies -> makes CMake build the agent before the test that runs it 
- TIMEOUT -> stops a test that runs too long, without it an agent that did start would run forever 

## Agent core
- Agent core -> the part of the agent that decides when to make and send reports, main just keeps calling it 
- Tick -> a call that gives the core the current time, it only does something if there's work due, there's one for sampling and one for sending, each called every 100ms 
- Transport -> the thing that sends a report, the core only knows it has a Send function 
- Interface -> class that only says which functions exist, other classes fill them in 
- virtual and = 0 -> a function with no code here, a class built on this one has to write it 
- virtual destructor -> makes sure the right cleanup runs when an object is deleted through the interface 
- GrpcTransport -> the real transport, sends reports to the collector over gRPC 
- Fake -> simple stand-in used in tests, the fake transport saves reports in a list instead of sending them 
- std::shared_ptr and std::unique_ptr -> pointers that free the object for us, shared can have several owners and unique only one 
- TEST_F and fixture class -> tests that share setup, each test gets a fresh copy of the class's variables 
- absl::InfinitePast -> a time before every other time, so the first tick always sends 
- sleep_for -> pauses the program for a length of time 

## Sequence numbers
- Sequence number -> number on each report, starting at 1 and going up by one, shows the order reports were made in so an old one can't replace a newer one 

## Report buffer
- Buffer -> holds reports the collector hasn't received yet, so a short outage leaves no gap in the data 
- Buffer limit -> at most 30 reports, when full the oldest is dropped so a long outage can't keep using more memory 
- Acknowledged -> the collector replied that it got the report, only then is it taken out of the buffer, if the reply gets lost it's sent again 
- std::deque -> list that's quick to add to and remove from at both ends, here new reports go in the back and the oldest leave from the front 
- push_back, front and pop_front -> add to the end, look at the first item and remove the first item 
- static constexpr -> a fixed value that belongs to the class and is known while building 
- std::size_t -> whole number type used for sizes and counts, never negative 
- std::iota -> fills a list with numbers going up by one, used in tests for the expected sequence numbers 

## Backoff
- Backoff -> after a failed send the agent waits before trying again, 1s at first and doubling each time, so a down collector isn't hammered 
- Cap -> the longest the wait grows to, here the interval, as waiting longer would only let the buffer fill up 
- Jitter -> a random change to each wait, here up to 20% either way, so agents don't all retry at the same moment 
- Reconnect backoff -> gRPC's own wait before reconnecting after the collector goes away, it grows up to 2 minutes by default and sends fail straight away until it ends, so we cap it at the interval 
- Channel arguments -> settings given when the channel is made, like the reconnect waits 
- absl::BitGen and absl::Uniform -> random number generator, and a random number between two values 
- std::min -> gives the smaller of two values 
- namespace with no name -> keeps a function private to its file 
- std::set -> list that keeps only one of each value, used in a test to count how many different waits there were 

## Sender thread
- Thread -> a second line of work running at the same time in one program, here sending has its own so a slow send doesn't delay sampling 
- std::jthread -> thread that asks itself to stop and waits to finish when it's destroyed 
- Stop token -> lets a thread check whether it's been asked to stop 
- Lambda -> a function written inline, [&] lets it use the variables around it and [this] the object's own 
- std::mutex -> lock that only one thread can hold at a time, here it guards the buffer as both threads use it 
- std::lock_guard -> takes the lock and gives it back automatically at the end of the block 
- Not locking while sending -> the core sends a copy of the report, otherwise sampling would have to wait for the send to finish 
- std::function -> variable that holds a function, the fake transport uses it to run something in the middle of a send 

## Config
- Config -> JSON file the collector reads when it starts, it lists the agents that are allowed to report, the services to check, the SLO window and where alerts go 
- JSON -> text format for data, like {"agents": ["pi", "laptop"]}, made of objects in {}, lists in [] and strings in "" 
- nlohmann/json -> library that reads JSON, one header file and no other setup 
- FetchContent -> CMake downloads a library while configuring, used only because the system package isn't installed 
- Validation -> checking the whole file before using any of it, so a bad file stops the collector instead of half working 
- Unknown field -> a name in the file that the collector doesn't use, rejected so a misspelled field can't be ignored silently 
- Discarded -> what nlohmann gives back for text that isn't JSON, used instead of an exception 
- std::string_view -> read-only look at some text without copying it 
- std::ranges::all_of -> checks that every item in a list passes a test 
- [](...) { } -> lambda, a small function written where it's used 
- std::set -> list that keeps one of each value, here used to spot an agent listed twice 
- Structured binding -> const auto& [key, value] splits a pair into two names 

## Report validation
- Collector core -> the part of the collector that decides things, with no gRPC in it so tests can give it reports directly 
- MonitorService -> now only passes each report to the core and turns the answer into a gRPC reply 
- Malformed -> a report that breaks a rule, like an empty name, a percentage outside 0 to 100 or an interval outside 1s to 5m 
- INVALID_ARGUMENT -> gRPC error for a request that is wrong, the agent sees it and the collector carries on 
- Rejected -> the collector answers with an error and logs why, nothing is stored except a count by reason for the metrics 
- NaN -> "not a number", a value that fails every comparison, so the check is written to make it fail 
- Ghost agent -> an agent made from a typo in a name, avoided by rejecting names not in the config 
- std::set contains -> asks whether a value is in the set 
- Pointer to member (&Class::function) -> points at a function of a class, used in a test to run the same check on three fields 
- if with an initializer -> if (auto x = f(); !x.ok()) makes x just for that check 
- constexpr -> value fixed while building, used for the interval limits 
- Test fixture class (SetUp) -> code that runs before each test, here it starts a collector on a free port 
- std::make_unique -> makes an object and gives back a pointer that frees it for us 

## Registry
- Registry -> the collector's record of every configured agent, with the latest report it sent and when it arrived 
- Receive time -> when the collector got the report, taken from its own clock because the agents' clocks can't be trusted 
- std::map -> list of pairs looked up by a key, here the agent name, kept in order of the name 
- Mutex in the core -> gRPC handles requests on several threads, so every read and write of the registry takes the lock 
- mutable -> lets a function marked const still lock the mutex 
- GetStatus -> gives a copy of the registry as a ClusterStatus, one entry per configured agent 
- Dangling reference -> a reference to something already destroyed, looping over part of a temporary does this, so the temporary goes in a variable first 
- Brace trap -> Config{{"a", "b"}} reads two strings as the start and end of a list, so the list is spelled out 

## Late and restarted reports
- Late report -> a report with a lower sequence number than the latest, it was made earlier so it can't replace newer data 
- Duplicate report -> the same sequence number again, sent twice when the agent never saw the first reply 
- Acknowledged but not applied -> the collector replies OK so the agent stops resending it, but doesn't store it 
- Restart -> an agent that was stopped and started begins again at sequence number 1 
- Restart drop -> a fall of 30 or more below the latest number counts as a restart, because a buffered report is never that far behind 
- Starting at 1 -> also counts as a restart, otherwise an agent restarted at report 5 would be ignored until it passed 5 again 

## Status RPC
- GetStatus RPC -> the call that asks the collector for the state of everything, the service just hands back the core's status 
- Silent agent -> one in the config that hasn't reported yet, it's listed with no last seen time and no report 
- has_ functions -> generated for optional fields, say whether a value was ever set 
- Message copy (*status = ...) -> fills the reply by copying a whole message into it 

## dhmctl
- dhmctl -> a small command-line program that asks the collector for its status and prints it, run as dhmctl status 
- Status table -> one row per agent with name, last seen, CPU, memory, disk and temperature, a - means there is no value 
- Services columns -> the services table also shows UPTIME, TARGET, BUDGET, BURN 1H, BURN 6H and INCIDENT, see the SLO numbers and Incidents sections 
- Last seen -> how long ago the collector got the agent's last report, worked out from the time passed in so tests can pick it 
- Deadline -> how long dhmctl waits for the collector before giving up, so a down collector gives an error instead of a hang 
- Exit code -> 0 means it worked and 1 means it didn't, so scripts can tell 

## Agent states
- UNKNOWN -> an agent the collector has never heard from, it can't go DOWN because there is no interval to miss yet 
- UP -> the agent reported and hasn't gone quiet 
- DOWN -> the agent has been quiet for 3 intervals in a row 
- Tick -> a function the collector calls about once a second with the time now, it checks which agents have gone quiet 
- Ticker thread -> a thread in the collector's main that calls Tick every second with the real time, the core itself never reads the clock 
- STATE column -> dhmctl status shows UP, DOWN or UNKNOWN for each agent next to its name 
- On-time report -> a report that arrives less than 3 intervals after the one before, a DOWN agent needs 2 in a row to be UP again, so a flapping laptop doesn't bounce between states 
- First report after DOWN -> counts as the first of the 2, as the gap before it is always long, a late one after that starts the count over 

## Service config
- Service -> something the collector checks, listed in the config with a name, a type (tcp, http, dns or backup), an SLO target and optional interval and timeout 
- SLO target -> the percent of checks that should pass, from 0 to 100 
- Interval and timeout -> how often a check runs (30s unless set) and how long it may take before it counts as failed (5s unless set), both at least 1ms 
- Service rules -> unique name of a-z, 0-9 and - that no agent has either, a known type, the fields that type needs, and the errors name the bad field like services[0].port 
- Service types -> tcp needs host and port, http needs url and can have expected_status like [200, 399] and bearer_token_file, dns needs host, port and query, backup needs status_file, a field of another type is rejected so a mix-up isn't ignored silently 
- std::map -> list of keys with a value each, here it maps each service type to the fields it may have, so ParseService has one table instead of an if for every type 
- expected_status -> list of the lowest and highest status that passes, whole numbers from 100 to 599 

## Scheduler
- Scheduler -> one thread that works out which checks are due and puts them in a queue 
- Worker pool -> 4 threads that take checks off the queue, so a slow check only holds up its own worker 
- Skipped round -> a service still being checked when it's due again is skipped, so slow checks can't pile up 
- std::condition_variable_any -> lets a thread sleep until it's told to wake or asked to stop, which a plain condition variable can't do with a stop token 
- std::stop_token -> how a jthread is asked to stop, the waits give up as soon as it's set 

## TCP check
- TCP check -> tries to open a connection to a host and port, and passes if it opens in time 
- Non-blocking connect -> connect returns at once and poll waits up to the timeout, so the check can give up 
- getaddrinfo -> turns a host name into addresses, the check tries each one because localhost can be both ::1 and 127.0.0.1 
- Listen backlog -> how many unanswered connections a listener holds, the timeout test fills it so the next connect hangs 

## HTTP check
- HTTP check -> sends a GET to a URL and passes if the status code is in the expected range within the timeout, 200 to 399 unless set 
- libcurl -> C library that makes HTTP requests, the check uses it so it doesn't have to speak HTTP by hand 
- Handle -> libcurl's object for one request, each check makes its own because the 4 workers can't share one 
- Redirect -> a 3xx answer telling the client to go somewhere else, the check doesn't follow it, so a 302 is judged as 302 
- Timeout -> covers the whole request, including looking up the name, which libcurl does for free 
- Error text -> a failure says why, like status 404 expected 200 to 399, a connection error, or timed out after 5s 
- Fake HTTP server -> a thread in the test that answers every request on localhost with one chosen status, counts them and keeps the last one, so a test can see the headers sent 

## Check results
- Check result -> pass or fail, how long it took and an error message, handed to the core with the time it finished 
- Unchecked service -> one in the config with no result yet, it's listed with no pass or fail, latency or error 
- Services table -> the second table in dhmctl status, one row per service with type, passed or failed, latency and error, a - means there is no value 

## DNS check
- DNS check -> asks one DNS server for the A record of a name and passes if it answers properly, host and port say which server, so it can ask Pi-hole itself and not the system resolver 
- A record -> the DNS record that holds a name's IPv4 address 
- UDP -> sends single packets with no connection, a DNS question and its answer are one packet each 
- Query packet -> 12 header bytes (ID, flags, counts), then the name as length-led labels like 7example3com0, then type A and class IN, built by hand in BuildDnsQuery 
- Query ID -> random number in the header that the answer must repeat, a different one means the answer isn't for our question 
- Answer code -> the last 4 bits of the flags, 0 is NOERROR and 3 is NXDOMAIN, meaning the name doesn't exist 
- Pass rule -> matching ID, NOERROR and at least one answer, anything else fails saying which, no reply fails with timed out, and a server whose port is closed fails with Connection refused at once, as the system tells us the packet had nowhere to go 
- Fake DNS server -> a UDP socket in the test that answers every query with a reply it builds from the query's ID 

## Backup check
- Backup check -> reads the status file the backup job writes and passes if the last run exited with 0 and finished less than 25 hours ago 
- Status file -> small JSON like {"finished_at": 1764633600, "exit_code": 0}, finished_at is Unix seconds 
- Unix seconds -> seconds since 1 January 1970, date +%s prints it, so a shell script can write it with no date parsing 
- Too old -> exactly 25 hours already fails, 25 hours is the limit and less than it passes 
- In the future -> a finish time more than 5 minutes ahead of the collector's clock fails, the 5 minutes allow for a small clock correction 
- Failures -> say which one it is: file missing, file malformed, exit code N, last run too old or last run in the future 

## Docker Compose
- Docker Compose -> starts several containers from one file, compose.yaml runs Grafana, Caddy, Pi-hole and Prometheus with docker compose up -d 
- Container -> a program packed with everything it needs, so it runs the same on the Pi and the laptop 
- Port mapping -> "8080:80" makes port 80 inside the container answer on port 8080 of the machine, Pi-hole's web page is on 8080 because Caddy has 80 
- PIHOLE_DNS_PORT -> setting for the machine port of Pi-hole's DNS, 53 on the Pi and 5354 on the laptop where its own resolver already uses 53, set it like PIHOLE_DNS_PORT=5354 docker compose up -d 
- ${NAME:-default} -> Compose uses the setting NAME, or the default after :- when it isn't set 
- Volume -> a folder Docker keeps outside the container, so Grafana's and Pi-hole's data survive a restart 
- Caddyfile -> Caddy's config, the one here answers ok on port 80 so the HTTP check has something to test 

## SLO numbers
- SLO window -> how far back uptime and the error budget count, slo_window in the config as "24h" or "30d", 30 days unless set, anything else stops the collector naming the field 
- Bucket -> counts of passed and failed checks for one service in one minute, the collector keeps these instead of every result so memory stays small 
- Leaving the window -> a bucket counts while it starts after now minus the window, so one that starts exactly a window ago is already out, and old buckets are deleted on every Tick 
- Uptime -> passed divided by total over the window, shown as a percent, and a - until the first result 
- Expected checks -> window divided by the service's interval, 24h at 5s is 17280 
- Error budget -> how many checks may fail, (1 - target) times the expected checks, 1% of 17280 is 172.8 
- Budget remaining -> 1 minus failed divided by the budget, shown as a percent, it goes negative once the budget is used up 
- Burn rate -> failure ratio of the last hour or the last 6 hours divided by (1 - target), 1.0 means failing exactly as fast as the target allows and 10 means ten times faster, a - means no results in that time 
- 100% target -> the budget is 0, so any failure shows -inf% budget and an infinite burn rate 
- std::erase_if -> deletes every item of a list or map that passes a test, used to drop old buckets 

## SLO file
- SLO file -> where the collector keeps the buckets and the open incidents between runs, set with --slo_file, slo.json in the current folder unless set 
- Saving -> every 60 seconds and once more on shutdown, so a crash loses at most the last 60 seconds 
- Temporary file and rename -> the collector writes slo.json.tmp and then renames it over slo.json, a rename can't be half done, so a crash mid-save leaves the old file whole 
- Loading -> on start the buckets are read back and the ones older than the window are dropped, buckets of a service no longer in the config are ignored 
- Restored incident -> an incident that was open at the last save is open again after the start, with no new alert, and its resolved message counts from when it first opened 
- Dropped incident -> a saved incident of something no longer in the config is left out on load, as it could never resolve 
- Restored agent incident -> the agent starts UNKNOWN as always, and its first report resolves the incident, since the 2 on-time reports only count from DOWN 
- Missing file -> means a first run, so history starts empty 
- Broken file -> stops startup with an error naming the file, because starting empty would overwrite it at the next save and lose history that might still be fixed by hand 
- Signal -> a message the system sends a program, Ctrl+C sends SIGINT and kill sends SIGTERM, by default both end the program at once without a final save 
- pthread_sigmask -> blocks signals in the calling thread and the threads it starts later, main does it first so only one thread is left to receive them 
- sigwait -> the signal thread waits in it until SIGINT or SIGTERM arrives, then asks the gRPC server to shut down so the final save can run 

## Incidents
- Incident -> one problem with one subject, from the moment it opens until it resolves, so a long outage is one alert and not one every few seconds 
- Subject -> what the incident is about, the service's name, the agent's name, or one of those followed by disk, fast burn or slow burn, which is why a service can't share a name with an agent 
- Incident rule -> OK becomes FIRING after 3 failures in a row, and FIRING becomes OK after 2 successes in a row, used for services and disks, with agents and burns deciding for themselves 
- In a row -> a result of the other kind starts the count over, so 2 failures, a pass and 2 failures never alert 
- Incident tracker -> the small class that holds the rule, it keeps the counts per subject and hands back an alert only when an incident opens or resolves 
- Agent incident -> opens when the agent goes DOWN and resolves when it is UP again, the agent states already do their own counting so the tracker doesn't count again 
- Alert -> what the collector wants to say, a subject, whether it is firing or resolved, the last error or how long it lasted 
- Notifier -> the interface the core sends alerts to, tests give it a fake one that just keeps them in a list 
- INCIDENT column -> dhmctl status shows open for a service with an open incident, disk and burn incidents aren't shown there 

## ntfy alerts
- ntfy -> a service that sends a push message to your phone from one HTTP POST, the app subscribes to a topic 
- Topic -> the name the phone app subscribes to, on ntfy.sh anyone who knows it can read it, so pick a long random one 
- ntfy config -> an optional ntfy object with url and topic, with it missing the collector logs a warning and sends no alerts 
- Alert text -> a firing alert is titled [DOWN] and the subject at high priority with the last error, a resolved one is titled [RESOLVED] and the subject with how long it lasted 
- Alert queue -> alerts wait in a list and one sender thread posts them, so checks and reports never wait for the network 
- Retries -> a failed post is tried again after 1s, 5s and 30s, then dropped with an error in the log 
- Waiting with a stop token -> the sender sleeps on a condition variable that also wakes when the sender is destroyed, so shutdown doesn't wait out a 30s retry 
- CURLOPT_FAILONERROR -> makes libcurl treat a 4xx or 5xx answer as a failure, so those are retried too 
- Fake HTTP listener -> a test server on localhost that fails the first requests and then answers, it checks the retries and the exact request posted 

## Disk alerts
- Disk incident -> opens after 3 reports in a row with the disk at or above 90%, with the subject like pi disk 
- Clearing line -> an open disk incident resolves after 2 reports in a row below 85%, a report from 85% to 90% starts that count over 
- Hysteresis -> using a higher line to open than to resolve, so a disk hovering around one number doesn't keep alerting 

## Fast burn alerts
- Fast burn -> the failures in the last hour have reached 2% of the error budget for the whole window and the last 5 minutes are still burning at 14.4 or more, so the service is using it up quickly 
- Fast burn incident -> subject like web fast burn, opens and resolves as soon as either window crosses its line, as an hour of results is already more than one blip 
- Checked on Tick -> also checked once a second, because failures leave the windows with time even if no new result arrives 
- No budget -> with a 100% target a single failure is a fast burn and a slow burn, and no failures never is 

## Metrics endpoint
- Metric -> a named number the collector hands out, like dhm_agent_up, all of ours start with dhm_ 
- Label -> name and value on a metric saying which one it is, like agent="pi", so one name covers every agent 
- Gauge -> a number that can go up and down, used for most of ours 
- Counter -> a number that only goes up until a restart, used for rejected reports 
- Histogram -> counts how many values fell at or under each limit, here check times from 5ms to 10s, so Grafana can show how slow checks usually are 
- prometheus-cpp -> library that serves the metrics page, CMake downloads it as there is no system package 
- /metrics -> the page Prometheus reads, plain text with one line per metric and label set 
- --metrics_port -> collector flag for the page's port, 9400 unless set, the collector stops at start if it can't use it 
- Collectable -> the interface prometheus-cpp calls on each scrape to get the numbers 
- try and catch -> how C++ handles a thrown error, used only because the library throws when the port can't be used 
- Built per scrape -> the numbers are gathered when the page is asked for, so a value that no longer exists just disappears 
- DOWN agent -> only its agent up line stays, as its last CPU and memory are old and would be graphed as current 
- Rejection reasons -> empty_name, unknown_agent, cpu_percent, mem_used_percent, disk_used_percent and interval_ms, all exported from 0 
- dhm_incident_open -> 1 or 0 for every subject, including disk, fast burn and slow burn 

## Prometheus
- Prometheus -> reads the metrics page every 15s and keeps the history, so it can be graphed 
- Scrape -> one read of the page 
- Target -> a page Prometheus is told to scrape, localhost:9090/targets shows whether it's UP 
- prometheus.yml -> its settings file in docker/, naming the collector as the only target 
- host.docker.internal -> name a container uses to reach the machine it runs on, where the collector is 

## Grafana
- Grafana -> web page on port 3000 that draws graphs from Prometheus's history 
- Data source -> where Grafana gets its numbers from, here Prometheus at http://prometheus:9090, the name containers use for each other 
- Dashboard -> one screen of panels, ours is docker/grafana/dashboards/health.json and opens as the home page 
- Panel -> one box on the dashboard, with its own query 
- PromQL -> Prometheus's query language, like dhm_incident_open == 1 for only the open incidents 
- Provisioning -> Grafana reads the data source and dashboard from files in the repo at start, so there's nothing to click and a deleted volume loses nothing 
- Value mapping -> shows a number as a word and color, like 0 as FAILING in red 
- .env -> file Compose reads settings from, kept out of git, it holds GF_SECURITY_ADMIN_PASSWORD, the password for the admin user, and Compose refuses to run without it 
- First start only -> Grafana saves the admin password in its volume when the volume is new, so changing .env later doesn't change it 
- Dashboard test -> reads the dashboard file and checks every query in it uses a metric the collector exports, so a misspelled metric name can't leave a panel empty 
- Count panel -> one big number, like count(dhm_check_success == 0) or vector(0), green at 0 and red from 1, the or vector(0) shows 0 instead of no data when nothing matches
- Merge transformation -> joins several queries into one table row per machine or service, so state and uptime sit side by side
- increase() -> how much a counter went up over a time span, like increase(dhm_rejected_reports_total[1h]) for the rejected reports panel, it ignores the drop to 0 when the collector restarts
- Threshold lines -> dashed lines drawn across a graph at fixed values, the burn rate panel has one at 6 and one at 14.4, so a line crossing them shows a burn alert's rate line
- legendFormat -> the name each line gets in a panel, {{service}} {{window}} on the burn rate panel so web 1h and web 6h are told apart
- Symlog scale -> a y-axis that is even near 0 and logarithmic further up, linearThreshold 10 sets where it changes, so 0, 6, 14.4, 20 and 200 are all readable on one panel
- Fixed axis range -> min -2 and max 250 on the burn rate panel, a soft min or max is ignored on a symlog scale, -2 leaves room under 0 and 250 is above the highest burn rate of a 99.5% target
- Panel description -> text shown from the info icon next to the title, the burn rate panel uses it to say thick lines are 1h and thin ones 6h
- Override -> a panel setting that applies only to the lines whose name matches, the burn rate panel draws every line ending in 1h thicker so the thin 6h line shows on top of it
- Infinite values -> Grafana leaves a gap where a value is +Inf or -Inf, so a 100% target service's burn line has gaps while it has failures, the alerts and dhmctl still show it as infinite

## Watchdog
- Watchdog -> a small program on a different machine that checks the collector, because the collector can't report its own death
- Health check -> the watchdog calls GetStatus, a reply shows the collector's server and state both work without a new endpoint
- Frozen process -> alive but not answering, pkill -STOP does this and -CONT undoes it, only a deadline notices it
- Straight to ntfy -> the watchdog sends its own alerts, as the collector may be the thing that's down
- Reconnect cap -> gRPC waits at most 1s before reconnecting, so a collector that is back isn't counted as down
- sleep_until -> sleeps until a set time, so a slow call doesn't stretch the 30s between calls

## Systemd
- systemd -> the Linux program that starts services at boot and watches them
- Unit file -> a text file telling systemd what to run and how, used for the agent, collector, watchdog and backup job
- Restart=on-failure -> starts the program again after a crash or kill -9, but not after a normal stop
- RestartSec -> the pause before restarting, so a crashing program doesn't spin
- StartLimitIntervalSec=0 -> systemd never gives up restarting
- EnvironmentFile -> a file in /etc/dhm with each machine's settings, so the same unit works everywhere
- --fromenv=ntfy_topic -> an Abseil option that reads a flag from the environment variable FLAGS_ntfy_topic, and only the program's own user and root can see its environment
- DynamicUser -> runs the program as a temporary user with few rights, instead of root, the agent and watchdog still use it
- User=dhm-collector -> the collector runs as a fixed system user made with useradd --system, so its group can own the secret files in /etc/dhm
- NoNewPrivileges -> the program and anything it starts can never gain more rights, set on the collector like on the backup service
- ProtectSystem=strict -> the whole file system is read-only for the program apart from its StateDirectory, so outside its own /tmp the collector can only write /var/lib/dhm
- ProtectHome=read-only -> home folders can be read but never changed
- PrivateTmp -> the program gets its own empty /tmp, so it can't see or leave files in the shared one
- RemoveIPC -> shared memory and message queues the user made are removed when the service stops
- 640 root:dhm-collector -> root can change the file, the collector's group can read it and nobody else can, used for config.json and grafana-token
- install -m 640 -o root -g dhm-collector -> copies or creates a file with its owner and rights already set, so a secret is never readable by everyone even for a moment
- StateDirectory -> systemd makes /var/lib/dhm for the collector's SLO history and /var/lib/dhm-backup for the backup status file
- cmake --install --component dhm -> copies only our programs and unit files to /usr/local, not the downloaded libraries
- daemon-reload -> makes systemd read new or changed unit files
- enable --now -> starts a service now and at every boot

## Restic backup
- restic -> makes encrypted snapshots of files so they can be restored later
- Repository -> where restic stores the snapshots, on the desktop for the Pi's backup
- Wrapper -> runs restic, writes the finish time and exit code for the collector, then returns that same exit code to systemd
- Atomic rename -> the wrapper writes and closes a temporary file in the same folder, then swaps it into place so the collector always opens a complete record
- Timer -> a systemd unit that starts the backup service at 02:00 local time every night and catches up if the Pi was off
- Dedicated backup user -> the backup runs as dhm-backup so it can keep its own SSH key and password file across runs without root rights
- Backup settings -> /etc/dhm/backup.env names the repository, password file, source directory and status file, with an example pointing at desktop over SFTP
- SFTP -> file transfer over SSH, used by restic to write snapshots to the desktop over the network

## Bazel
- Bazel -> a second build tool next to CMake, it rebuilds only what changed and gets the exact same dependency versions on every machine
- Resource limits -> .bazelrc caps Bazel at 4 compile jobs and 40% of RAM, so building gRPC, protobuf and abseil from source doesn't overload the laptop
- bazelisk -> starts the Bazel version named in .bazelversion, so everyone uses the same one
- MODULE.bazel -> lists the dependencies and their versions, which Bazel downloads from the Bazel Central Registry
- MODULE.bazel.lock -> records exactly what was downloaded, so later builds get the same files
- BUILD.bazel -> says what each folder builds, like CMakeLists.txt does for CMake
- Bazel target -> one thing Bazel can build, named like //:dhm-agent, where // is the repo root
- genrule -> runs a command to make files, used here to run protoc and the gRPC plugin on monitor.proto
- Quoted includes -> Bazel offers a dependency's headers to #include "absl/..." only, so a <absl/...> include would silently pick up the system's own copy
- Test timeout -> .bazelrc makes short mean 10s and moderate 20s, so a hung test fails as fast as under CMake

## Deploy
- Tailscale -> a private network between the three machines, so each can reach the others wherever they are connected
- MagicDNS -> Tailscale's name lookup, it lets pi, desktop and laptop be used as addresses on every machine
- Example config -> config.json.example is the real three-machine config, with every service addressed by its Tailscale hostname
- Empty ntfy topic -> the example leaves it blank so the collector refuses to start until a private topic is set, instead of alerting to a public one
- DNS stub listener -> Ubuntu's own DNS helper on port 53, turned off on the Pi so Pi-hole can use that port
- 100.100.100.100 -> Tailscale's own resolver, it answers for the machine names and passes other names on
- Release build -> compiles with optimisations on, used on the machines, while tests use the default build
- -j2 -> compiles two files at a time, so the Pi's memory isn't filled during the build
- authorized_keys -> the list of public keys allowed to log in as a user, here the Pi's backup key on the desktop
- GRPC_DNS_RESOLVER -> picks how gRPC looks up names, native means the system's own lookup, which knows the Tailscale names at once

## README
- SVG -> an image format written as text, used for the architecture diagram so GitHub shows it whole at a fixed size and it can still be edited like code
- details block -> an HTML tag GitHub shows as a closed section that opens on a click, used to fold the deploy steps so the page opens on the design, failure tests and postmortem
- Blameless postmortem -> a write-up of an incident with its impact, timeline, root cause, fix and lessons, about what in the system let it happen rather than who made a mistake
- Multi-window burn rate -> burn-rate alerts that look at a short and a longer window together, from Google's SRE Workbook, the way to cover services the one-hour fast burn line can't reach

## Failure tests
- Failure test -> breaking one thing on purpose on the real machines, to see that it's noticed and which alerts arrive
- SIGKILL -> ends a program at once with no chance to clean up, systemd sees a crash and starts it again after waiting 2 s, set by RestartSec
- systemctl stop -> ends a service on purpose, so systemd leaves it stopped
- ntfy message log -> ntfy.sh keeps a topic's recent messages, and adding /json?poll=1 to the topic's address lists them with their times
- fallocate -> sets disk space aside for a file without writing anything, so filling a large disk to 92% takes a second and deleting the file frees it just as fast
- Node loss -> one machine drops off the network while it keeps running, tested by turning off the laptop's Wi-Fi
- Network partition -> machines are cut off from each other and the outside world, tested by turning off the hotspot all three share
- Head-of-line blocking -> the alert at the front of a queue holds up every alert behind it, here each unsendable alert held the rest for about 42 s of retries
- Lone resolved alert -> a [RESOLVED] that arrives without its [DOWN], here from the watchdog on the laptop, which couldn't send its [DOWN] while offline and then saw the collector again

## Multi-window burn-rate alerts
- Burn rule -> one row of a small table, a name, a long window with a share of the budget, and a short window with a burn rate, one function checks every row
- Long window -> counts failed checks against a share of the budget, so one failure just after the first start isn't read as a 100% failure ratio over the hour
- Short window -> the burn rate over the last few minutes, so the alert resolves soon after the failures stop instead of when they leave the long window
- Short window length -> at least 2 check intervals, so the 5-minute backup check always has a result in its window and doesn't resolve and reopen between checks
- Empty short window -> counts as below the line, since checks that have stopped can't prove a service is still burning
- Slow burn -> the failures in the last 6 hours have reached 5% of the budget and the last 30 minutes still burn at 6 or more, which catches a service failing too slowly for the fast burn but still emptying its budget in days
- Slow burn incident -> subject like web slow burn, its own incident with its own alerts, saved and restored across a restart like the others
- Reachable -> a rule with burn rate R can only fire when R times (1 - target) is 1 or less, as no more than every check can fail, so the fast burn covers targets from 93.1% and the slow burn from 83.3%, which takes in the 95% SSH and backup checks and, with the slow burn, the 90% laptop SSH check
- window label -> on dhm_slo_burn_rate, 1h or 6h, the usual Prometheus way to export one measurement over several spans
- Ticket tier -> the SRE Workbook's third rule, 10% of the budget in 3 days, raised as a ticket instead of a page, left out because the project has only phone alerts and no ticket queue

## Clock incident
- Real-time clock -> a battery-backed clock that keeps the time while a machine is off, the Pi 4 has none, so it boots with an old date until it gets the time over the network
- clock-epoch -> the file /usr/lib/clock-epoch, systemd sets the clock to at least its date at boot, on the Pi that is 12 Oct 2026, so every boot starts there
- chrony -> the Pi's time sync program, it asks NTP servers for the time
- Clock step -> chrony jumping the clock straight to the right time instead of slowing or speeding it, on 8 Dec it jumped the Pi forward 57 days about 48 s after boot
- makestep 1 3 -> chrony setting that allows a step only in its first 3 updates and only when the clock is more than 1 s off, later errors are corrected slowly
- Out of bounds samples -> Prometheus refuses samples older than what its database already holds, so the scrapes stamped 12 Oct were dropped instead of stored

## Bearer token
- Bearer token -> a secret string sent in the Authorization: Bearer header, whoever holds it is let in, so it's kept like a password
- bearer_token_file -> optional field of an http service holding the path of a file with the token, so the secret itself never sits in config.json, a log line or an error
- Read on every check -> the file is read again each time, so a new token works without a restart, and a missing or empty file fails only that service's check with an error naming the path
- CURLAUTH_BEARER -> libcurl's option for sending a bearer token, it adds the header itself, so the token isn't built into a header string by hand

## Grafana data source check
- /api/health -> Grafana's own health page, it only shows the web server answers, so it passed all through the 8 Dec incident while every panel was empty
- /api/datasources/uid/prometheus/health -> asks Grafana to query its Prometheus data source, 200 when that works and 404 Plugin not registered when the plugin is missing, so the grafana check now calls it
- Service account -> a Grafana user for a program instead of a person, dhm-collector has the Viewer role, enough to ask about the data source and nothing more
- Service account token -> the password-like key of a service account, made once through Grafana's API and kept in /etc/dhm/grafana-token, without it the endpoint answers 401
- Bundled plugin -> an older copy of the Prometheus plugin inside the Grafana image, used when none is installed in its volume, so on the Pi moving the installed one aside left the data source working with version 13.2.7
- Compose override -> a second file given with -f after compose.yaml whose settings are added on top, used for the detection test so nothing in the repo changed and recreating Grafana without it undid everything
- Empty folder mount -> mounting an empty folder over a folder in the image hides what the image has there, the detection test hid the bundled plugin this way so Grafana had no Prometheus plugin at all, like on 8 Dec

## Image pinning
- Image tag -> the name after the colon in an image like grafana/grafana:13.3.2, it picks which version Docker pulls
- latest -> a tag that moves to each new release, so a pull or a fresh machine can bring a different Grafana with different behaviour without any change in the repo
- Pinned tag -> an exact version like caddy:2.11.9, so every pull gets the version that was tested, upgrading becomes a deliberate change to compose.yaml
- Digest -> the sha256 of an image's contents, the one thing that can never point at other contents, kept out of compose.yaml because a version tag is readable and enough for a home setup

## Waiting for the clock
- time-sync.target -> a systemd point in the boot that is reached once the clock is known to be right, services ordered after it start with the real time
- chrony-wait -> a service that waits until chrony has synced the clock and then lets time-sync.target be reached, it gives up after 180 s
- Drop-in -> a small file in /etc/systemd/system/<unit>.service.d/ that adds settings to a unit without changing its own file, used here for docker.service, which comes from Ubuntu
- Wants= and After= -> Wants pulls time-sync.target into the boot, After makes the service wait for it, together they delay the start without making it depend on the time arriving
- Wants= instead of Requires= -> with Requires a chrony-wait timeout would stop Docker and the collector from starting at all, with Wants they start about 3 minutes late on whatever clock the Pi has
- TimeoutStartSec -> how long systemd lets a service take to start before it kills it and marks it failed, 180 s for chrony-wait, on the Pi a chrony-wait that never finished let Docker and the collector start 180 s after it began
- Override ExecStart -> an empty ExecStart= line in a drop-in clears the unit's command, so the next ExecStart= replaces it, the timeout test used this to make chrony-wait run sleep 600
- short-monotonic -> journalctl -o short-monotonic prints seconds since boot instead of the clock time, so a boot with a 57-day clock jump still reads in order, chrony's wrong by line shows 0.000000 there, so its stepped line gives the real time
