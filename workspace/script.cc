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
    std::string dataRate;     // Client access link bandwidth (per-flow rate limit)
    double startTime;         // in seconds
    uint32_t clientId;
};
 
// ============================================================================
// Unified Metrics Tracking - CWND + Flow stats over time
// ============================================================================
struct ClientMetrics {
    uint32_t clientId;
    std::string algorithm;
    uint32_t cwnd = 0;                    // bytes
    double throughput = 0.0;              // Mbps (instantaneous)
    double avgDelay = 0.0;                // ms (windowed)
    double packetLossRate = 0.0;          // percentage (windowed)
    uint64_t txBytes = 0;                 // cumulative
    uint64_t rxBytes = 0;                 // cumulative
    uint32_t txPackets = 0;               // cumulative
    uint32_t rxPackets = 0;               // cumulative
    uint32_t lostPackets = 0;             // cumulative
};

struct MetricsSnapshot {
    double time;
    std::map<uint32_t, ClientMetrics> metrics;  // Key: clientId
};

struct ClientState {
    std::string algorithm;
    Ipv4Address ipAddress;
    FlowId flowId;
    uint32_t latestCwnd = 0;
};

std::vector<MetricsSnapshot> g_metricsSnapshots;
std::map<uint32_t, ClientState> g_clientState;
double g_sampleInterval = 0.1;

Ptr<FlowMonitor> g_flowMonitor;
Ptr<Ipv4FlowClassifier> g_classifier;

// Previous flow stats for delta calculations
struct PreviousFlowStats {
    uint64_t rxBytes = 0;
    uint32_t rxPackets = 0;
    uint32_t txPackets = 0;
    uint32_t lostPackets = 0;
    Time lastRxTime = Seconds(0);
    int64_t delaySum = 0;  // in nanoseconds
};
std::map<FlowId, PreviousFlowStats> g_previousStats;

static void CwndChangeCallback(uint32_t clientId, uint32_t oldCwnd, uint32_t newCwnd) {
    g_clientState[clientId].latestCwnd = newCwnd;
}

static void SampleMetrics() {
    MetricsSnapshot snapshot;
    snapshot.time = Simulator::Now().GetSeconds();
    
    // Initialize metrics for all clients (maintains invariant)
    for (const auto& entry : g_clientState) {
        uint32_t clientId = entry.first;
        const ClientState& state = entry.second;
        ClientMetrics& metrics = snapshot.metrics[clientId];
        
        metrics.clientId = clientId;
        metrics.algorithm = state.algorithm;
        metrics.cwnd = state.latestCwnd;
    }
    
    // Sample flow monitor stats
    if (!g_flowMonitor) {
        g_metricsSnapshots.push_back(snapshot);
        if (Simulator::Now() < Simulator::GetMaximumSimulationTime()) {
            Simulator::Schedule(Seconds(g_sampleInterval), &SampleMetrics);
        }
        return;
    }
    
    g_flowMonitor->CheckForLostPackets();
    std::map<FlowId, FlowMonitor::FlowStats> stats = g_flowMonitor->GetFlowStats();
    
    for (const auto& entry : g_clientState) {
        uint32_t clientId = entry.first;
        FlowId flowId = entry.second.flowId;
        ClientMetrics& metrics = snapshot.metrics[clientId];
        
        auto statsIt = stats.find(flowId);
        if (statsIt == stats.end()) {
            continue;
        }
        
        const FlowMonitor::FlowStats& currentStats = statsIt->second;
        PreviousFlowStats& prevStats = g_previousStats[flowId];
        
        uint64_t deltaRxBytes = currentStats.rxBytes - prevStats.rxBytes;
        uint32_t deltaRxPackets = currentStats.rxPackets - prevStats.rxPackets;
        uint32_t deltaTxPackets = currentStats.txPackets - prevStats.txPackets;
        uint32_t deltaLostPackets = currentStats.lostPackets - prevStats.lostPackets;
        
        metrics.throughput = (deltaRxBytes * 8.0) / (g_sampleInterval * 1e6);
        
        if (deltaRxPackets > 0) {
            int64_t deltaDelaySum = currentStats.delaySum.GetNanoSeconds() - prevStats.delaySum;
            metrics.avgDelay = (deltaDelaySum / 1e6) / deltaRxPackets;
        }
        
        if (deltaTxPackets > 0) {
            metrics.packetLossRate = (deltaLostPackets * 100.0) / deltaTxPackets;
        }
        
        metrics.txBytes = currentStats.txBytes;
        metrics.rxBytes = currentStats.rxBytes;
        metrics.txPackets = currentStats.txPackets;
        metrics.rxPackets = currentStats.rxPackets;
        metrics.lostPackets = currentStats.lostPackets;
        
        prevStats.rxBytes = currentStats.rxBytes;
        prevStats.rxPackets = currentStats.rxPackets;
        prevStats.txPackets = currentStats.txPackets;
        prevStats.lostPackets = currentStats.lostPackets;
        prevStats.delaySum = currentStats.delaySum.GetNanoSeconds();
    }
    
    g_metricsSnapshots.push_back(snapshot);
    
    if (Simulator::Now() < Simulator::GetMaximumSimulationTime()) {
        Simulator::Schedule(Seconds(g_sampleInterval), &SampleMetrics);
    }
}
 
 // ============================================================================
 // CSV Output Functions
 // ============================================================================
static void WriteUnifiedMetricsToCSV(const std::string& filename, 
                                     const std::vector<MetricsSnapshot>& snapshots) {
    if (snapshots.empty()) {
        return;
    }
    
    std::ofstream outFile(filename);
    
    std::vector<uint32_t> clientIds;
    for (const auto& entry : snapshots[0].metrics) {
        clientIds.push_back(entry.first);
    }
    std::sort(clientIds.begin(), clientIds.end());
    
    outFile << "Time_s";
    for (uint32_t clientId : clientIds) {
        const ClientMetrics& m = snapshots[0].metrics.at(clientId);
        std::string prefix = "Client" + std::to_string(clientId) + "_" + m.algorithm;
        outFile << "," << prefix << "_CWND_bytes"
                << "," << prefix << "_Throughput_Mbps"
                << "," << prefix << "_AvgDelay_ms"
                << "," << prefix << "_PacketLossRate_Percent"
                << "," << prefix << "_TxBytes"
                << "," << prefix << "_RxBytes"
                << "," << prefix << "_TxPackets"
                << "," << prefix << "_RxPackets"
                << "," << prefix << "_LostPackets";
    }
    outFile << "\n";
    
    for (const auto& snapshot : snapshots) {
        outFile << snapshot.time;
        
        for (uint32_t clientId : clientIds) {
            const ClientMetrics& m = snapshot.metrics.at(clientId);
            outFile << "," << m.cwnd
                    << "," << m.throughput
                    << "," << m.avgDelay
                    << "," << m.packetLossRate
                    << "," << m.txBytes
                    << "," << m.rxBytes
                    << "," << m.txPackets
                    << "," << m.rxPackets
                    << "," << m.lostPackets;
        }
        outFile << "\n";
    }
    
    outFile.close();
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
     std::string bottleneckBandwidth = "30Mbps";
     std::string bottleneckDelay = "10ms";
     std::string accessLinkBandwidth = "100Mbps";
     std::string accessLinkDelay = "1ms";
     uint32_t bottleneckQueueSize = 50;  // packets (roughly 1× BDP for proper congestion signals)
     std::string outputPrefix = "scratch/workspace/tcp_comparison";
     
    // Available TCP algorithms: TcpNewReno, TcpReno, TcpCubic, TcpBbr, TcpDctcp, 
    // TcpHighSpeed, TcpHtcp, TcpVegas, TcpScalable, TcpVeno, TcpBic, TcpYeah, TcpIllinois, TcpWestwood, TcpWestwoodPlus
    
    // ========================================================================
    // Example Configurations - Uncomment one scenario at a time
    // ========================================================================
    
    // Scenario 1: NewReno vs NewReno (Fair Sharing)
    // Bottleneck: 30Mbps, Queue: 50 packets (1×BDP), Expected: ~15Mbps each
    // std::vector<ClientConfig> clientConfigs = {
    //     {"TcpNewReno", "30Mbps", 0.0, 0},
    //     {"TcpNewReno", "30Mbps", 0.0, 1}
    // };
    
    // Scenario 2: NewReno vs NewReno (Asymmetric rates, both bottlenecked)
    // Bottleneck: 30Mbps, Queue: 50 packets, Flow0 capped at 20Mbps, Flow1 at 15Mbps
    // std::vector<ClientConfig> clientConfigs = {
    //     {"TcpNewReno", "20Mbps", 0.0, 0},
    //     {"TcpNewReno", "15Mbps", 0.0, 1}
    // };
    
    // Scenario 3: Reno vs Reno (Fair Sharing)
    // Bottleneck: 30Mbps, Queue: 50 packets, Expected: ~15Mbps each
    // std::vector<ClientConfig> clientConfigs = {
    //     {"TcpReno", "30Mbps", 0.0, 0},
    //     {"TcpReno", "30Mbps", 0.0, 1}
    // };
    
    // Scenario 4: Cubic vs Cubic (Fair Sharing, can handle larger queues)
    // Bottleneck: 30Mbps, Queue: 50-100 packets work well, Expected: ~15Mbps each
    // std::vector<ClientConfig> clientConfigs = {
    //     {"TcpCubic", "30Mbps", 0.0, 0},
    //     {"TcpCubic", "30Mbps", 0.0, 1}
    // };
    
    // Scenario 5: Cubic vs Cubic (Asymmetric rates)
    // Bottleneck: 50Mbps, Queue: 75 packets, Flow0 capped at 35Mbps, Flow1 at 20Mbps
    // std::vector<ClientConfig> clientConfigs = {
    //     {"TcpCubic", "35Mbps", 0.0, 0},
    //     {"TcpCubic", "20Mbps", 0.0, 1}
    // };
    
    // Scenario 6: BBR vs BBR (Known to be unfair! One flow often dominates)
    // Bottleneck: 30Mbps, Queue: 25-50 packets, Expected: Unequal sharing (BBR flaw)
    // std::vector<ClientConfig> clientConfigs = {
    //     {"TcpBbr", "30Mbps", 0.0, 0},
    //     {"TcpBbr", "30Mbps", 0.0, 1}
    // };
    
    // Scenario 7: BBR vs BBR (Staggered start - reduces unfairness)
    // Bottleneck: 30Mbps, Queue: 50 packets, Start times offset
    // std::vector<ClientConfig> clientConfigs = {
    //     {"TcpBbr", "30Mbps", 0.0, 0},
    //     {"TcpBbr", "30Mbps", 2.0, 1}  // Start 2s later
    // };
    
    // Scenario 8: NewReno vs Cubic (Fairly balanced)
    // Bottleneck: 30Mbps, Queue: 50 packets, Both compete fairly
    // std::vector<ClientConfig> clientConfigs = {
    //     {"TcpNewReno", "30Mbps", 0.0, 0},
    //     {"TcpCubic", "30Mbps", 0.0, 1}
    // };
    
    // Scenario 9: NewReno vs BBR (BBR tends to dominate)
    // Bottleneck: 30Mbps, Queue: 50 packets, BBR gets 20-25Mbps, NewReno gets rest
    // std::vector<ClientConfig> clientConfigs = {
    //     {"TcpNewReno", "30Mbps", 0.0, 0},
    //     {"TcpBbr", "30Mbps", 0.0, 1}
    // };
    
    // Scenario 10: Cubic vs BBR (BBR slightly aggressive)
    // Bottleneck: 30Mbps, Queue: 50 packets, BBR gets slight advantage
    // std::vector<ClientConfig> clientConfigs = {
    //     {"TcpCubic", "30Mbps", 0.0, 0},
    //     {"TcpBbr", "30Mbps", 0.0, 1}
    // };
    
    // Scenario 11: Reno vs NewReno (NewReno slightly better)
    // Bottleneck: 30Mbps, Queue: 50 packets, NewReno recovers faster from loss
    // std::vector<ClientConfig> clientConfigs = {
    //     {"TcpReno", "30Mbps", 0.0, 0},
    //     {"TcpNewReno", "30Mbps", 0.0, 1}
    // };
    
    // Scenario 12: High BDP scenario (Long distance, high bandwidth)
    // Bottleneck: 100Mbps, Delay: 50ms, Queue: 400 packets (1×BDP), Cubic excels here
    // Note: Change bottleneckBandwidth="100Mbps" and bottleneckDelay="50ms" for this
    // std::vector<ClientConfig> clientConfigs = {
    //     {"TcpCubic", "100Mbps", 0.0, 0},
    //     {"TcpNewReno", "100Mbps", 0.0, 1}
    // };
    
    // Current Active Configuration
    std::vector<ClientConfig> clientConfigs = {
        {"TcpCubic", "50Mbps", 0.0, 0},
        {"TcpNewReno", "10Mbps", 0.0, 1}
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
    cmd.AddValue("sampleInterval", "Metrics sampling interval in seconds", g_sampleInterval);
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
    PointToPointHelper bottleneckLink;
    bottleneckLink.SetDeviceAttribute("DataRate", StringValue(bottleneckBandwidth));
    bottleneckLink.SetChannelAttribute("Delay", StringValue(bottleneckDelay));
    
    // Client to left router connections - each with configured dataRate
    std::vector<NetDeviceContainer> clientDevices;
    for (uint32_t i = 0; i < numClients; ++i) {
        PointToPointHelper clientLink;
        clientLink.SetDeviceAttribute("DataRate", StringValue(clientConfigs[i].dataRate));
        clientLink.SetChannelAttribute("Delay", StringValue(accessLinkDelay));
        NetDeviceContainer link = clientLink.Install(clients.Get(i), routers.Get(0));
        clientDevices.push_back(link);
    }
    
    // Bottleneck link
    NetDeviceContainer bottleneckDevices = bottleneckLink.Install(routers.Get(0), routers.Get(1));
    
    // Right router to server connections - use high bandwidth (no rate limiting needed on return path)
    PointToPointHelper serverLink;
    serverLink.SetDeviceAttribute("DataRate", StringValue(accessLinkBandwidth));
    serverLink.SetChannelAttribute("Delay", StringValue(accessLinkDelay));
    
    std::vector<NetDeviceContainer> serverDevices;
    for (uint32_t i = 0; i < numClients; ++i) {
        NetDeviceContainer link = serverLink.Install(routers.Get(1), servers.Get(i));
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
    
    // Initialize client state
    for (uint32_t i = 0; i < numClients; ++i) {
        uint32_t clientId = clientConfigs[i].clientId;
        g_clientState[clientId].algorithm = clientConfigs[i].ccAlgorithm;
        g_clientState[clientId].ipAddress = clientInterfaces[i].GetAddress(0);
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
        sourceHelper.SetAttribute("MaxBytes", UintegerValue(0));
        
        ApplicationContainer sourceApp = sourceHelper.Install(clients.Get(i));
        sourceApp.Start(Seconds(clientConfigs[i].startTime));
        sourceApp.Stop(Seconds(simulationTime));
        
        Simulator::Schedule(Seconds(clientConfigs[i].startTime + 0.001), [i, &clientConfigs, &clients]() {
            Ptr<Node> node = clients.Get(i);
            Ptr<Application> app = node->GetApplication(0);
            Ptr<BulkSendApplication> bulkSend = DynamicCast<BulkSendApplication>(app);
            if (!bulkSend) {
                return;
            }
            
            Ptr<Socket> socket = bulkSend->GetSocket();
            if (!socket) {
                return;
            }
            
            uint32_t clientId = clientConfigs[i].clientId;
            socket->TraceConnectWithoutContext("CongestionWindow", 
                MakeBoundCallback(&CwndChangeCallback, clientId));
        });
    }
    
    // ========================================================================
    // Install Flow Monitor
    // ========================================================================
    FlowMonitorHelper flowmonHelper;
    g_flowMonitor = flowmonHelper.InstallAll();
    g_classifier = DynamicCast<Ipv4FlowClassifier>(flowmonHelper.GetClassifier());
    
    Simulator::Schedule(Seconds(0.1), []() {
        g_flowMonitor->CheckForLostPackets();
        std::map<FlowId, FlowMonitor::FlowStats> stats = g_flowMonitor->GetFlowStats();
        
        for (const auto& flow : stats) {
            Ipv4FlowClassifier::FiveTuple t = g_classifier->FindFlow(flow.first);
            
            for (auto& clientEntry : g_clientState) {
                if (clientEntry.second.ipAddress == t.sourceAddress) {
                    clientEntry.second.flowId = flow.first;
                    break;
                }
            }
        }
    });
    
    // ========================================================================
    // Start Periodic Metrics Sampling
    // ========================================================================
    // Schedule first sample slightly after earliest client starts
    double firstSampleTime = clientConfigs[0].startTime;
    for (const auto& config : clientConfigs) {
        if (config.startTime < firstSampleTime) {
            firstSampleTime = config.startTime;
        }
    }
    Simulator::Schedule(Seconds(firstSampleTime + 0.1), &SampleMetrics);
    
    Simulator::Stop(Seconds(simulationTime));
    Simulator::Run();
    
    WriteUnifiedMetricsToCSV(outputPrefix + "_results.csv", g_metricsSnapshots);
    
    Simulator::Destroy();
    return 0;
}