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
// Unified Metrics Tracking - CWND + Flow stats over time
// ============================================================================
struct MetricsSnapshot {
    double time;
    std::map<std::string, uint32_t> cwndByAlgorithm;
    std::map<std::string, double> throughputByAlgorithm;     // Mbps
    std::map<std::string, double> avgDelayByAlgorithm;       // ms
    std::map<std::string, double> packetLossRateByAlgorithm; // percentage
    std::map<std::string, uint64_t> txBytesByAlgorithm;
    std::map<std::string, uint64_t> rxBytesByAlgorithm;
    std::map<std::string, uint32_t> txPacketsByAlgorithm;
    std::map<std::string, uint32_t> rxPacketsByAlgorithm;
    std::map<std::string, uint32_t> lostPacketsByAlgorithm;
};

std::vector<MetricsSnapshot> g_metricsSnapshots;
std::map<std::string, uint32_t> g_latestCwndByAlgorithm;
double g_sampleInterval = 0.01; // 10ms sampling interval

// Global references for periodic sampling
Ptr<FlowMonitor> g_flowMonitor;
Ptr<Ipv4FlowClassifier> g_classifier;
std::map<std::string, FlowId> g_flowIdByAlgorithm;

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

// Trace callback to track latest CWND value
static void CwndChangeCallback(std::string algorithm, uint32_t oldCwnd, uint32_t newCwnd) {
    g_latestCwndByAlgorithm[algorithm] = newCwnd;
}

// Periodically sample all metrics (synchronized)
static void SampleMetrics() {
    MetricsSnapshot snapshot;
    snapshot.time = Simulator::Now().GetSeconds();
    
    // Copy current CWND values
    snapshot.cwndByAlgorithm = g_latestCwndByAlgorithm;
    
    // Sample flow monitor stats
    if (g_flowMonitor) {
        g_flowMonitor->CheckForLostPackets();
        std::map<FlowId, FlowMonitor::FlowStats> stats = g_flowMonitor->GetFlowStats();
        
        for (const auto& entry : g_flowIdByAlgorithm) {
            const std::string& algorithm = entry.first;
            FlowId flowId = entry.second;
            
            auto statsIt = stats.find(flowId);
            if (statsIt == stats.end()) {
                continue;
            }
            
            const FlowMonitor::FlowStats& currentStats = statsIt->second;
            PreviousFlowStats& prevStats = g_previousStats[flowId];
            
            // Calculate deltas
            uint64_t deltaRxBytes = currentStats.rxBytes - prevStats.rxBytes;
            uint32_t deltaRxPackets = currentStats.rxPackets - prevStats.rxPackets;
            
            // Instantaneous throughput (Mbps)
            double throughput = (deltaRxBytes * 8.0) / (g_sampleInterval * 1e6);
            snapshot.throughputByAlgorithm[algorithm] = throughput;
            
            // Average delay for packets in this window (ms)
            if (deltaRxPackets > 0) {
                int64_t deltaDelaySum = currentStats.delaySum.GetNanoSeconds() - prevStats.delaySum;
                double avgDelay = (deltaDelaySum / 1e6) / deltaRxPackets;  // Convert to ms
                snapshot.avgDelayByAlgorithm[algorithm] = avgDelay;
            } else {
                snapshot.avgDelayByAlgorithm[algorithm] = 0.0;
            }
            
            // Packet loss rate in this window
            uint32_t deltaTxPackets = currentStats.txPackets - prevStats.txPackets;
            uint32_t deltaLostPackets = currentStats.lostPackets - prevStats.lostPackets;
            if (deltaTxPackets > 0) {
                double lossRate = (deltaLostPackets * 100.0) / deltaTxPackets;
                snapshot.packetLossRateByAlgorithm[algorithm] = lossRate;
            } else {
                snapshot.packetLossRateByAlgorithm[algorithm] = 0.0;
            }
            
            // Store cumulative counters
            snapshot.txBytesByAlgorithm[algorithm] = currentStats.txBytes;
            snapshot.rxBytesByAlgorithm[algorithm] = currentStats.rxBytes;
            snapshot.txPacketsByAlgorithm[algorithm] = currentStats.txPackets;
            snapshot.rxPacketsByAlgorithm[algorithm] = currentStats.rxPackets;
            snapshot.lostPacketsByAlgorithm[algorithm] = currentStats.lostPackets;
            
            // Update previous stats
            prevStats.rxBytes = currentStats.rxBytes;
            prevStats.rxPackets = currentStats.rxPackets;
            prevStats.txPackets = currentStats.txPackets;
            prevStats.lostPackets = currentStats.lostPackets;
            prevStats.delaySum = currentStats.delaySum.GetNanoSeconds();
        }
    }
    
    // Store snapshot
    g_metricsSnapshots.push_back(snapshot);
    
    // Schedule next sample
    if (Simulator::Now() < Simulator::GetMaximumSimulationTime()) {
        Simulator::Schedule(Seconds(g_sampleInterval), &SampleMetrics);
    }
}
 
 // ============================================================================
 // CSV Output Functions
 // ============================================================================
static void WriteUnifiedMetricsToCSV(const std::string& filename, 
                                     const std::vector<MetricsSnapshot>& snapshots) {
    std::ofstream outFile(filename);
    
    if (!outFile.is_open()) {
        NS_LOG_ERROR("Failed to open file: " << filename);
        return;
    }
    
    if (snapshots.empty()) {
        NS_LOG_WARN("No metrics snapshots to write");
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
    
    // Write header: Time_s, then for each algorithm: all metrics
    outFile << "Time_s";
    for (const auto& algo : sortedAlgos) {
        outFile << "," << algo << "_CWND_bytes"
                << "," << algo << "_Throughput_Mbps"
                << "," << algo << "_AvgDelay_ms"
                << "," << algo << "_PacketLossRate_Percent"
                << "," << algo << "_TxBytes"
                << "," << algo << "_RxBytes"
                << "," << algo << "_TxPackets"
                << "," << algo << "_RxPackets"
                << "," << algo << "_LostPackets";
    }
    outFile << "\n";
    
    // Write data rows - one row per snapshot (synchronized timestamp)
    for (const auto& snapshot : snapshots) {
        outFile << snapshot.time;
        
        for (const auto& algo : sortedAlgos) {
            // Write CWND
            outFile << ",";
            auto cwndIt = snapshot.cwndByAlgorithm.find(algo);
            outFile << (cwndIt != snapshot.cwndByAlgorithm.end() ? cwndIt->second : 0);
            
            // Write instantaneous throughput
            outFile << ",";
            auto tputIt = snapshot.throughputByAlgorithm.find(algo);
            outFile << (tputIt != snapshot.throughputByAlgorithm.end() ? tputIt->second : 0.0);
            
            // Write average delay
            outFile << ",";
            auto delayIt = snapshot.avgDelayByAlgorithm.find(algo);
            outFile << (delayIt != snapshot.avgDelayByAlgorithm.end() ? delayIt->second : 0.0);
            
            // Write packet loss rate
            outFile << ",";
            auto lossIt = snapshot.packetLossRateByAlgorithm.find(algo);
            outFile << (lossIt != snapshot.packetLossRateByAlgorithm.end() ? lossIt->second : 0.0);
            
            // Write cumulative counters
            outFile << ",";
            auto txBytesIt = snapshot.txBytesByAlgorithm.find(algo);
            outFile << (txBytesIt != snapshot.txBytesByAlgorithm.end() ? txBytesIt->second : 0);
            
            outFile << ",";
            auto rxBytesIt = snapshot.rxBytesByAlgorithm.find(algo);
            outFile << (rxBytesIt != snapshot.rxBytesByAlgorithm.end() ? rxBytesIt->second : 0);
            
            outFile << ",";
            auto txPacketsIt = snapshot.txPacketsByAlgorithm.find(algo);
            outFile << (txPacketsIt != snapshot.txPacketsByAlgorithm.end() ? txPacketsIt->second : 0);
            
            outFile << ",";
            auto rxPacketsIt = snapshot.rxPacketsByAlgorithm.find(algo);
            outFile << (rxPacketsIt != snapshot.rxPacketsByAlgorithm.end() ? rxPacketsIt->second : 0);
            
            outFile << ",";
            auto lostPacketsIt = snapshot.lostPacketsByAlgorithm.find(algo);
            outFile << (lostPacketsIt != snapshot.lostPacketsByAlgorithm.end() ? lostPacketsIt->second : 0);
        }
        outFile << "\n";
    }
    
    outFile.close();
    NS_LOG_INFO("Unified time-series metrics written to: " << filename);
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
         {"TcpBbr", "10Mbps", 0.0, 1}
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
    // Install Flow Monitor
    // ========================================================================
    FlowMonitorHelper flowmonHelper;
    g_flowMonitor = flowmonHelper.InstallAll();
    g_classifier = DynamicCast<Ipv4FlowClassifier>(flowmonHelper.GetClassifier());
    
    // Map flows to algorithms based on source IP
    Simulator::Schedule(Seconds(0.1), [&clientConfigs, &clientInterfaces]() {
        g_flowMonitor->CheckForLostPackets();
        std::map<FlowId, FlowMonitor::FlowStats> stats = g_flowMonitor->GetFlowStats();
        
        for (const auto& flow : stats) {
            Ipv4FlowClassifier::FiveTuple t = g_classifier->FindFlow(flow.first);
            
            for (uint32_t i = 0; i < clientConfigs.size(); ++i) {
                Ipv4Address clientAddr = clientInterfaces[i].GetAddress(0);
                if (t.sourceAddress == clientAddr) {
                    g_flowIdByAlgorithm[clientConfigs[i].ccAlgorithm] = flow.first;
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
     
     // ========================================================================
     // Run Simulation
     // ========================================================================
     NS_LOG_INFO("Starting simulation for " << simulationTime << " seconds...");
     Simulator::Stop(Seconds(simulationTime));
     Simulator::Run();
     
    // ========================================================================
    // Write Results to CSV
    // ========================================================================
    WriteUnifiedMetricsToCSV(outputPrefix + "_results.csv", g_metricsSnapshots);
     
     // ========================================================================
     // Cleanup
     // ========================================================================
     Simulator::Destroy();
     NS_LOG_INFO("Simulation completed successfully");
     
     return 0;
 }