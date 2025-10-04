/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */
/*
 * TCP Congestion Control Algorithm Comparison Script
 * Supports dumbbell topology with configurable clients, algorithms, rates, and start times
 */

 #include "ns3/core-module.h"
 #include "ns3/network-module.h"
 #include "ns3/internet-module.h"
 #include "ns3/point-to-point-module.h"
 #include "ns3/applications-module.h"
 #include "ns3/traffic-control-module.h"
 #include "ns3/flow-monitor-module.h"
 
 #include <fstream>
 #include <map>
 #include <vector>
 #include <string>
 #include <set>
 #include <algorithm>
 
 using namespace ns3;
 
 NS_LOG_COMPONENT_DEFINE("TcpCongestionComparison");
 
 // ============================================================================
 // Configuration Structure - Represents a single client's setup
 // ============================================================================
 struct ClientConfig {
     std::string ccAlgorithm;  // "TcpNewReno", "TcpCubic", "TcpBbr"
     std::string dataRate;     // e.g., "10Mbps", "5Mbps"
     double startTime;         // in seconds
     uint32_t clientId;
 };
 
 // ============================================================================
 // Metrics Collection - Per-flow statistics
 // ============================================================================
 struct FlowMetrics {
     uint32_t clientId;
     std::string ccAlgorithm;
     uint64_t txBytes;
     uint64_t rxBytes;
     uint32_t txPackets;
     uint32_t rxPackets;
     uint32_t lostPackets;
     double throughput;        // Mbps
     double avgDelay;          // ms
     double packetLossRate;    // percentage
     
     FlowMetrics() : clientId(0), txBytes(0), rxBytes(0), txPackets(0), 
                     rxPackets(0), lostPackets(0), throughput(0.0), 
                     avgDelay(0.0), packetLossRate(0.0) {}
 };
 
// ============================================================================
// CWND Tracking - Hybrid approach: trace updates + synchronized sampling
// ============================================================================
struct CwndSnapshot {
    double time;
    std::map<std::string, uint32_t> cwndByAlgorithm;  // algorithm -> cwnd value
};

std::vector<CwndSnapshot> g_cwndSnapshots;
std::map<std::string, uint32_t> g_latestCwndByAlgorithm;  // Track latest CWND per algorithm
double g_cwndSampleInterval = 0.01; // 10ms sampling interval

// Trace callback to track latest CWND value
static void CwndChangeCallback(std::string algorithm, uint32_t oldCwnd, uint32_t newCwnd) {
    g_latestCwndByAlgorithm[algorithm] = newCwnd;
}

// Periodically sample CWND from tracked values (synchronized)
static void SampleCwnd() {
    CwndSnapshot snapshot;
    snapshot.time = Simulator::Now().GetSeconds();
    
    // Copy current CWND values from all tracked algorithms
    snapshot.cwndByAlgorithm = g_latestCwndByAlgorithm;
    
    // Only store snapshot if we have data from at least one algorithm
    if (!snapshot.cwndByAlgorithm.empty()) {
        g_cwndSnapshots.push_back(snapshot);
    }
    
    // Schedule next sample
    if (Simulator::Now() < Simulator::GetMaximumSimulationTime()) {
        Simulator::Schedule(Seconds(g_cwndSampleInterval), &SampleCwnd);
    }
}
 
 // ============================================================================
 // CSV Output Functions
 // ============================================================================
 static void WriteFlowMetricsToCSV(const std::string& filename, 
                                   const std::vector<FlowMetrics>& metrics) {
     std::ofstream outFile(filename);
     
     if (!outFile.is_open()) {
         NS_LOG_ERROR("Failed to open file: " << filename);
         return;
     }
     
     // Header
     outFile << "ClientID,Algorithm,TxBytes,RxBytes,TxPackets,RxPackets,"
             << "LostPackets,Throughput_Mbps,AvgDelay_ms,PacketLossRate_Percent\n";
     
     // Data rows
     for (const auto& m : metrics) {
         outFile << m.clientId << ","
                 << m.ccAlgorithm << ","
                 << m.txBytes << ","
                 << m.rxBytes << ","
                 << m.txPackets << ","
                 << m.rxPackets << ","
                 << m.lostPackets << ","
                 << m.throughput << ","
                 << m.avgDelay << ","
                 << m.packetLossRate << "\n";
     }
     
     outFile.close();
     NS_LOG_INFO("Flow metrics written to: " << filename);
 }
 
static void WriteCwndToCSV(const std::string& filename, 
                           const std::vector<CwndSnapshot>& snapshots) {
    std::ofstream outFile(filename);
    
    if (!outFile.is_open()) {
        NS_LOG_ERROR("Failed to open file: " << filename);
        return;
    }
    
    if (snapshots.empty()) {
        NS_LOG_WARN("No CWND snapshots to write");
        outFile.close();
        return;
    }
    
    // Collect all unique algorithms across all snapshots
    std::set<std::string> allAlgorithms;
    for (const auto& snapshot : snapshots) {
        for (const auto& entry : snapshot.cwndByAlgorithm) {
            allAlgorithms.insert(entry.first);
        }
    }
    
    // Create sorted list of algorithms for consistent column ordering
    std::vector<std::string> sortedAlgos(allAlgorithms.begin(), allAlgorithms.end());
    std::sort(sortedAlgos.begin(), sortedAlgos.end());
    
    // Write header: Time_s, Algorithm1_CWND, Algorithm2_CWND, ...
    outFile << "Time_s";
    for (const auto& algo : sortedAlgos) {
        outFile << "," << algo << "_CWND_bytes";
    }
    outFile << "\n";
    
    // Write data rows - one row per snapshot (synchronized timestamp)
    for (const auto& snapshot : snapshots) {
        outFile << snapshot.time;
        
        for (const auto& algo : sortedAlgos) {
            outFile << ",";
            auto it = snapshot.cwndByAlgorithm.find(algo);
            if (it != snapshot.cwndByAlgorithm.end()) {
                outFile << it->second;
            } else {
                // Algorithm not active at this time (e.g., hasn't started yet)
                outFile << "0";
            }
        }
        outFile << "\n";
    }
    
    outFile.close();
    NS_LOG_INFO("CWND data written to: " << filename);
}
 
 // ============================================================================
 // Topology Setup
 // ============================================================================
 static void ConfigureTcpAlgorithm(uint32_t nodeId, const std::string& algorithm) {
     std::string tcpType = "ns3::" + algorithm;
     Config::Set("/NodeList/" + std::to_string(nodeId) + "/$ns3::TcpL4Protocol/SocketType",
                 TypeIdValue(TypeId::LookupByName(tcpType)));
 }
 
 // ============================================================================
 // Main Simulation Function
 // ============================================================================
 int main(int argc, char *argv[]) {
     // ========================================================================
     // Default Configuration
     // ========================================================================
     double simulationTime = 60.0;  // seconds
     std::string bottleneckBandwidth = "10Mbps";
     std::string bottleneckDelay = "10ms";
     std::string accessLinkBandwidth = "100Mbps";
     std::string accessLinkDelay = "1ms";
     uint32_t bottleneckQueueSize = 100;  // packets
     std::string outputPrefix = "scratch/workspace/tcp_comparison";
     
     // Default client configurations (2-client dumbbell)
     std::vector<ClientConfig> clientConfigs = {
         {"TcpNewReno", "10Mbps", 0.0, 0},
         {"TcpCubic", "10Mbps", 0.0, 1}
     };
     
     // ========================================================================
     // Command Line Parsing
     // ========================================================================
    CommandLine cmd;
    cmd.AddValue("simTime", "Simulation time in seconds", simulationTime);
    cmd.AddValue("bottleneckBw", "Bottleneck bandwidth", bottleneckBandwidth);
    cmd.AddValue("bottleneckDelay", "Bottleneck delay", bottleneckDelay);
    cmd.AddValue("queueSize", "Bottleneck queue size in packets", bottleneckQueueSize);
    cmd.AddValue("outputPrefix", "Prefix for output files", outputPrefix);
    cmd.AddValue("cwndInterval", "CWND sampling interval in seconds", g_cwndSampleInterval);
    cmd.Parse(argc, argv);
     
     // ========================================================================
     // Setup: Enable logging and configure TCP defaults
     // ========================================================================
     Time::SetResolution(Time::NS);
     
     Config::SetDefault("ns3::TcpSocket::SegmentSize", UintegerValue(1448));
     Config::SetDefault("ns3::TcpSocket::DelAckCount", UintegerValue(1));
     Config::SetDefault("ns3::DropTailQueue<Packet>::MaxSize", 
                        QueueSizeValue(QueueSize(QueueSizeUnit::PACKETS, bottleneckQueueSize)));
     
     // ========================================================================
     // Create Nodes
     // ========================================================================
     uint32_t numClients = clientConfigs.size();
     
     NodeContainer clients;
     clients.Create(numClients);
     
     NodeContainer routers;
     routers.Create(2);  // bottleneck routers
     
     NodeContainer servers;
     servers.Create(numClients);
     
     // ========================================================================
     // Install Internet Stack with per-client TCP algorithm
     // ========================================================================
     InternetStackHelper stack;
     
     // Install on routers and servers with default TCP
     stack.Install(routers);
     stack.Install(servers);
     
     // Install on clients with specific TCP algorithms
     for (uint32_t i = 0; i < numClients; ++i) {
         InternetStackHelper clientStack;
         clientStack.Install(clients.Get(i));
         ConfigureTcpAlgorithm(clients.Get(i)->GetId(), clientConfigs[i].ccAlgorithm);
     }
     
     // ========================================================================
     // Create Links - Dumbbell Topology
     // ========================================================================
     PointToPointHelper accessLink;
     accessLink.SetDeviceAttribute("DataRate", StringValue(accessLinkBandwidth));
     accessLink.SetChannelAttribute("Delay", StringValue(accessLinkDelay));
     
     PointToPointHelper bottleneckLink;
     bottleneckLink.SetDeviceAttribute("DataRate", StringValue(bottleneckBandwidth));
     bottleneckLink.SetChannelAttribute("Delay", StringValue(bottleneckDelay));
     
     // Client to left router connections
     std::vector<NetDeviceContainer> clientDevices;
     for (uint32_t i = 0; i < numClients; ++i) {
         NetDeviceContainer link = accessLink.Install(clients.Get(i), routers.Get(0));
         clientDevices.push_back(link);
     }
     
     // Bottleneck link
     NetDeviceContainer bottleneckDevices = bottleneckLink.Install(routers.Get(0), routers.Get(1));
     
     // Right router to server connections
     std::vector<NetDeviceContainer> serverDevices;
     for (uint32_t i = 0; i < numClients; ++i) {
         NetDeviceContainer link = accessLink.Install(routers.Get(1), servers.Get(i));
         serverDevices.push_back(link);
     }
     
     // ========================================================================
     // Assign IP Addresses
     // ========================================================================
     Ipv4AddressHelper address;
     std::vector<Ipv4InterfaceContainer> clientInterfaces;
     std::vector<Ipv4InterfaceContainer> serverInterfaces;
     
     // Client links
     for (uint32_t i = 0; i < numClients; ++i) {
         std::ostringstream subnet;
         subnet << "10.1." << (i + 1) << ".0";
         address.SetBase(subnet.str().c_str(), "255.255.255.0");
         clientInterfaces.push_back(address.Assign(clientDevices[i]));
     }
     
     // Bottleneck link
     address.SetBase("10.2.1.0", "255.255.255.0");
     Ipv4InterfaceContainer bottleneckInterfaces = address.Assign(bottleneckDevices);
     
     // Server links
     for (uint32_t i = 0; i < numClients; ++i) {
         std::ostringstream subnet;
         subnet << "10.3." << (i + 1) << ".0";
         address.SetBase(subnet.str().c_str(), "255.255.255.0");
         serverInterfaces.push_back(address.Assign(serverDevices[i]));
     }
     
     // Enable routing
     Ipv4GlobalRoutingHelper::PopulateRoutingTables();
     
     // ========================================================================
     // Install Applications
     // ========================================================================
     uint16_t port = 50000;
     
     // Install sink applications on servers
     for (uint32_t i = 0; i < numClients; ++i) {
         Address sinkLocalAddress(InetSocketAddress(Ipv4Address::GetAny(), port + i));
         PacketSinkHelper sinkHelper("ns3::TcpSocketFactory", sinkLocalAddress);
         ApplicationContainer sinkApp = sinkHelper.Install(servers.Get(i));
         sinkApp.Start(Seconds(0.0));
         sinkApp.Stop(Seconds(simulationTime));
     }
     
     // Install bulk send applications on clients
     for (uint32_t i = 0; i < numClients; ++i) {
         Address serverAddress(InetSocketAddress(serverInterfaces[i].GetAddress(1), port + i));
         BulkSendHelper sourceHelper("ns3::TcpSocketFactory", serverAddress);
         sourceHelper.SetAttribute("MaxBytes", UintegerValue(0)); // unlimited
         
         ApplicationContainer sourceApp = sourceHelper.Install(clients.Get(i));
         sourceApp.Start(Seconds(clientConfigs[i].startTime));
         sourceApp.Stop(Seconds(simulationTime));
         
        // Connect to CWND trace for continuous tracking
        Simulator::Schedule(Seconds(clientConfigs[i].startTime + 0.001), [i, &clientConfigs, &clients]() {
            Ptr<Node> node = clients.Get(i);
            Ptr<Application> app = node->GetApplication(0);
            Ptr<BulkSendApplication> bulkSend = DynamicCast<BulkSendApplication>(app);
            
            if (bulkSend) {
                Ptr<Socket> socket = bulkSend->GetSocket();
                if (socket) {
                    std::string algorithm = clientConfigs[i].ccAlgorithm;
                    socket->TraceConnectWithoutContext("CongestionWindow", 
                        MakeBoundCallback(&CwndChangeCallback, algorithm));
                }
            }
        });
    }
    
    // ========================================================================
    // Start Periodic CWND Sampling
    // ========================================================================
    // Schedule first sample slightly after earliest client starts
    double firstSampleTime = clientConfigs[0].startTime;
    for (const auto& config : clientConfigs) {
        if (config.startTime < firstSampleTime) {
            firstSampleTime = config.startTime;
        }
    }
    Simulator::Schedule(Seconds(firstSampleTime + 0.01), &SampleCwnd);
     
     // ========================================================================
     // Install Flow Monitor
     // ========================================================================
     FlowMonitorHelper flowmonHelper;
     Ptr<FlowMonitor> flowMonitor = flowmonHelper.InstallAll();
     
     // ========================================================================
     // Run Simulation
     // ========================================================================
     NS_LOG_INFO("Starting simulation for " << simulationTime << " seconds...");
     Simulator::Stop(Seconds(simulationTime));
     Simulator::Run();
     
     // ========================================================================
     // Collect and Process Metrics
     // ========================================================================
     std::vector<FlowMetrics> allMetrics;
     
     flowMonitor->CheckForLostPackets();
     Ptr<Ipv4FlowClassifier> classifier = DynamicCast<Ipv4FlowClassifier>(
         flowmonHelper.GetClassifier());
     
     std::map<FlowId, FlowMonitor::FlowStats> stats = flowMonitor->GetFlowStats();
     
     for (const auto& flow : stats) {
         Ipv4FlowClassifier::FiveTuple t = classifier->FindFlow(flow.first);
         
         // Match flow to client based on source address
         for (uint32_t i = 0; i < numClients; ++i) {
             Ipv4Address clientAddr = clientInterfaces[i].GetAddress(0);
             
             if (t.sourceAddress != clientAddr) {
                 continue;
             }
             
             FlowMetrics metrics;
             metrics.clientId = clientConfigs[i].clientId;
             metrics.ccAlgorithm = clientConfigs[i].ccAlgorithm;
             metrics.txBytes = flow.second.txBytes;
             metrics.rxBytes = flow.second.rxBytes;
             metrics.txPackets = flow.second.txPackets;
             metrics.rxPackets = flow.second.rxPackets;
             metrics.lostPackets = flow.second.lostPackets;
             
             double duration = flow.second.timeLastRxPacket.GetSeconds() - 
                             flow.second.timeFirstTxPacket.GetSeconds();
             
             if (duration > 0) {
                 metrics.throughput = (flow.second.rxBytes * 8.0) / (duration * 1e6);
             }
             
             if (flow.second.rxPackets > 0) {
                 metrics.avgDelay = flow.second.delaySum.GetMilliSeconds() / 
                                  flow.second.rxPackets;
             }
             
             if (flow.second.txPackets > 0) {
                 metrics.packetLossRate = (flow.second.lostPackets * 100.0) / 
                                         flow.second.txPackets;
             }
             
             allMetrics.push_back(metrics);
             break;
         }
     }
     
    // ========================================================================
    // Write Results to CSV
    // ========================================================================
    WriteFlowMetricsToCSV(outputPrefix + "_flow_metrics.csv", allMetrics);
    WriteCwndToCSV(outputPrefix + "_cwnd.csv", g_cwndSnapshots);
     
     // ========================================================================
     // Cleanup
     // ========================================================================
     Simulator::Destroy();
     NS_LOG_INFO("Simulation completed successfully");
     
     return 0;
 }