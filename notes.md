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