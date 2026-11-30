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
- Port sharing -> Linux lets two gRPC servers use the same port by default, turned off so a second collector fails to start 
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