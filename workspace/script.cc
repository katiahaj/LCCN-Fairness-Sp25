#include "ns3/core-module.h"
#include "ns3/network-module.h"
#include "ns3/internet-module.h"
#include "ns3/point-to-point-module.h"
#include "ns3/applications-module.h"
#include "ns3/point-to-point-layout-module.h"
#include "ns3/flow-monitor-module.h"
#include "ns3/bulk-send-application.h"
#include "ns3/tcp-dctcp.h"
#include "ns3/traffic-control-module.h"

#include <iostream>
#include <fstream>
#include <vector>
#include <string>
#include <algorithm>
#include <sstream>
#include <nlohmann/json.hpp>

using namespace ns3;
using json = nlohmann::json;

NS_LOG_COMPONENT_DEFINE("TcpExperimentFramework");

// Configuration structures
struct FlowConfig {
    std::string algorithm;
    std::string delay;
    std::string dataRate;
    double startTime;  // in seconds
};

struct SimulationConfig {
    std::vector<FlowConfig> flows;
    double stopTime;
    uint32_t bottleneckQueueSize;
    bool ecnEnabled;
    std::string bottleneckRate;
    std::string bottleneckDelay;
    std::string outputFile;
};

// Global state for tracing
Ptr<FlowMonitor> g_monitor;
FlowMonitorHelper* g_flowMonitorHelper;
NodeContainer g_senderNodes;
Ipv4InterfaceContainer g_senderInterfaces;
std::vector<uint32_t> g_cwnd;
std::ofstream* g_outputFile;

// Helper Functions
double CalculateJainsFairnessIndex(const std::vector<double>& throughputs)
{
    double sum = 0, sumOfSquares = 0;
    for (const auto& x : throughputs) { sum += x; sumOfSquares += x * x; }
    if (sumOfSquares == 0) return 1.0;
    return (sum * sum) / (throughputs.size() * sumOfSquares);
}

double CalculateGFairnessIndex(const std::vector<double>& throughputs)
{
    if (throughputs.empty()) return 1.0;
    
    double maxVal = *std::max_element(throughputs.begin(), throughputs.end());
    if (maxVal == 0) return 1.0;
    
    const double PI = 3.14159265358979323846;
    const double k = 2.0;  // Sensitivity parameter (common value: k=2)
    double logSum = 0.0;
    
    for (const auto& x : throughputs) {
        double ratio = x / (2.0 * maxVal);
        double sineVal = std::sin(PI * ratio);
        if (sineVal <= 0) return 0.0;
        logSum += std::log(sineVal);
    }
    
    return std::exp(logSum / (throughputs.size() * k));
}

std::string SerializeFlowConfig(const FlowConfig& flow)
{
    std::ostringstream oss;
    oss << flow.algorithm << "_d" << flow.delay << "_r" << flow.dataRate 
        << "_offset" << flow.startTime << "s";
    return oss.str();
}

SimulationConfig ParseConfig(const std::string& jsonString)
{
    json j = json::parse(jsonString);
    
    SimulationConfig config;
    config.stopTime = j.value("stopTime", 200.0);
    config.bottleneckQueueSize = j.value("bottleneckQueueSize", 10);
    config.ecnEnabled = j.value("ecnEnabled", false);
    config.bottleneckRate = j.value("bottleneckRate", "10Mbps");
    config.bottleneckDelay = j.value("bottleneckDelay", "20ms");
    config.outputFile = j.value("outputFile", "scratch/workspace/results.csv");
    
    for (const auto& flow : j["flows"]) {
        FlowConfig fc;
        fc.algorithm = flow["algorithm"];
        fc.delay = flow.value("delay", "5ms");
        fc.dataRate = flow.value("dataRate", "1000Mbps");
        fc.startTime = flow.value("startTime", 0.0);
        config.flows.push_back(fc);
    }
    
    return config;
}

SimulationConfig LoadConfigFromFile(const std::string& filename)
{
    std::ifstream file(filename);
    std::stringstream buffer;
    buffer << file.rdbuf();
    return ParseConfig(buffer.str());
}

void RecordPeriodicStats(double interval, const std::vector<std::string>& flowLabels)
{
    static std::map<FlowId, uint64_t> lastReceivedBytes;
    
    g_monitor->CheckForLostPackets();
    auto stats = g_monitor->GetFlowStats();
    auto classifier = DynamicCast<Ipv4FlowClassifier>(g_flowMonitorHelper->GetClassifier());
    
    double timeInSeconds = Simulator::Now().GetSeconds();
    size_t nFlows = g_senderInterfaces.GetN();
    std::vector<double> throughputs(nFlows, 0.0);
    std::vector<uint32_t> losses(nFlows, 0);
    std::vector<double> rtts(nFlows, 0.0);
    
    for (const auto& [flowId, flowStats] : stats) {
        auto fiveTuple = classifier->FindFlow(flowId);
        for (uint32_t i = 0; i < nFlows; ++i) {
            if (g_senderInterfaces.GetAddress(i) != fiveTuple.sourceAddress) continue;
            
            throughputs[i] = (flowStats.rxBytes - lastReceivedBytes[flowId]) / interval;
            losses[i] = flowStats.txPackets - flowStats.rxPackets;
            
            // Calculate mean RTT from delaySum and rxPackets
            if (flowStats.rxPackets > 0) {
                rtts[i] = (flowStats.delaySum.GetMilliSeconds() / flowStats.rxPackets);
            }
            
            lastReceivedBytes[flowId] = flowStats.rxBytes;
            break;
        }
    }
    
    double jainsFairness = CalculateJainsFairnessIndex(throughputs);
    double gFairness = CalculateGFairnessIndex(throughputs);
    
    *g_outputFile << timeInSeconds;
    for (const auto& val : throughputs) *g_outputFile << "," << val;
    for (const auto& val : losses) *g_outputFile << "," << val;
    for (const auto& val : g_cwnd) *g_outputFile << "," << val;
    for (const auto& val : rtts) *g_outputFile << "," << val;
    *g_outputFile << "," << jainsFairness << "," << gFairness << std::endl;
    
    Simulator::Schedule(Seconds(interval), &RecordPeriodicStats, interval, flowLabels);
}

void CwndChangeCallback(uint32_t index, uint32_t oldCwnd, uint32_t newCwnd)
{
    if (index < g_cwnd.size()) {
        g_cwnd[index] = newCwnd;
    }
}

void ConnectSingleCwndTrace(uint32_t flowIndex)
{
    std::string path = "/NodeList/" + std::to_string(g_senderNodes.Get(flowIndex)->GetId()) + 
                      "/$ns3::TcpL4Protocol/SocketList/0/CongestionWindow";
    Config::ConnectWithoutContext(path, MakeBoundCallback(&CwndChangeCallback, flowIndex));
}

void WriteOutputHeader(const std::vector<std::string>& flowLabels)
{
    *g_outputFile << "Time";
    for (const auto& label : flowLabels) *g_outputFile << "," << label << "_Bps";
    for (const auto& label : flowLabels) *g_outputFile << "," << label << "_PktLoss";
    for (const auto& label : flowLabels) *g_outputFile << "," << label << "_Cwnd";
    for (const auto& label : flowLabels) *g_outputFile << "," << label << "_RTT";
    *g_outputFile << ",JainsFairnessIndex,GFairnessIndex" << std::endl;
}

void ConfigureGlobalDefaults()
{
    Config::SetDefault("ns3::TcpSocket::SegmentSize", UintegerValue(1448));
    Config::SetDefault("ns3::TcpSocket::InitialSlowStartThreshold", UintegerValue(65535));
    
    // Fix for CUBIC cwnd freeze: increase socket buffers to allow cwnd growth
    // Default ~128KB is too small; set to 4MB to avoid buffer-limiting cwnd
    Config::SetDefault("ns3::TcpSocket::SndBufSize", UintegerValue(4194304));  // 4 MB
    Config::SetDefault("ns3::TcpSocket::RcvBufSize", UintegerValue(4194304));  // 4 MB
    
    GlobalValue::Bind("ChecksumEnabled", BooleanValue(false));
}

void ConfigureEcnIfNeeded(bool ecnEnabled)
{
    if (!ecnEnabled) return;
    
    Config::SetDefault("ns3::TcpL4Protocol::SocketType", StringValue("ns3::TcpDctcp"));
    Config::SetDefault("ns3::RedQueueDisc::UseEcn", BooleanValue(true));
}

void SetTcpAlgorithm(Ptr<Node> node, const std::string& algorithm)
{
    TypeId tcpTid = TypeId::LookupByName("ns3::Tcp" + algorithm);
    node->GetObject<TcpL4Protocol>()->SetAttribute("SocketType", TypeIdValue(tcpTid));
}

int main(int argc, char* argv[])
{
    ConfigureGlobalDefaults();
    
    std::string configJson = "";
    std::string configFile = "";
    uint32_t seed = 1;
    
    CommandLine cmd;
    cmd.AddValue("config", "JSON configuration string", configJson);
    cmd.AddValue("configFile", "JSON configuration file path", configFile);
    cmd.AddValue("seed", "Random seed for simulation", seed);
    cmd.Parse(argc, argv);
    
    RngSeedManager::SetSeed(seed);
    
    // Load configuration (file takes precedence)
    SimulationConfig config = configFile.empty() ? ParseConfig(configJson) : LoadConfigFromFile(configFile);
    
    uint32_t nFlows = config.flows.size();
    g_cwnd.resize(nFlows, 0);
    
    ConfigureEcnIfNeeded(config.ecnEnabled);
    
    // Create topology
    NodeContainer receiverNodes, routerNodes;
    g_senderNodes.Create(nFlows);
    receiverNodes.Create(nFlows);
    routerNodes.Create(2);
    
    Ptr<Node> leftRouter = routerNodes.Get(0);
    Ptr<Node> rightRouter = routerNodes.Get(1);
    
    // Setup network devices
    PointToPointHelper p2pLeaf, p2pRouter;
    p2pRouter.SetDeviceAttribute("DataRate", StringValue(config.bottleneckRate));
    p2pRouter.SetChannelAttribute("Delay", StringValue(config.bottleneckDelay));
    
    NetDeviceContainer senderDevices, receiverDevices;
    for (uint32_t i = 0; i < nFlows; ++i) {
        p2pLeaf.SetDeviceAttribute("DataRate", StringValue(config.flows[i].dataRate));
        p2pLeaf.SetChannelAttribute("Delay", StringValue(config.flows[i].delay));
        senderDevices.Add(p2pLeaf.Install(g_senderNodes.Get(i), leftRouter).Get(0));
    }
    
    for (uint32_t i = 0; i < nFlows; ++i) {
        p2pLeaf.SetDeviceAttribute("DataRate", StringValue(config.flows[i].dataRate));
        p2pLeaf.SetChannelAttribute("Delay", StringValue("5ms"));
        receiverDevices.Add(p2pLeaf.Install(receiverNodes.Get(i), rightRouter).Get(0));
    }
    
    NetDeviceContainer routerDevices = p2pRouter.Install(leftRouter, rightRouter);
    
    // Install Internet stack
    InternetStackHelper stack;
    stack.Install(g_senderNodes);
    stack.Install(receiverNodes);
    stack.Install(routerNodes);
    
    // Configure queue discipline
    TrafficControlHelper tch;
    if (config.ecnEnabled) {
        tch.SetRootQueueDisc("ns3::RedQueueDisc", "MaxSize", 
                            StringValue(std::to_string(config.bottleneckQueueSize) + "p"));
    } else {
        tch.SetRootQueueDisc("ns3::FifoQueueDisc", "MaxSize", 
                            StringValue(std::to_string(config.bottleneckQueueSize) + "p"));
    }
    tch.Install(routerDevices);
    
    // Set TCP algorithms per flow
    if (!config.ecnEnabled) {
        for (uint32_t i = 0; i < nFlows; ++i) {
            SetTcpAlgorithm(g_senderNodes.Get(i), config.flows[i].algorithm);
        }
    }
    
    // Assign IP addresses
    Ipv4AddressHelper leftIp, rightIp, routerIp;
    leftIp.SetBase("10.1.0.0", "255.255.255.0");
    rightIp.SetBase("10.2.0.0", "255.255.255.0");
    routerIp.SetBase("10.3.1.0", "255.255.255.0");
    
    Ipv4InterfaceContainer receiverInterfaces;
    for (uint32_t i = 0; i < nFlows; ++i) {
        NetDeviceContainer link(senderDevices.Get(i), leftRouter->GetDevice(i));
        Ipv4InterfaceContainer ifaces = leftIp.Assign(link);
        g_senderInterfaces.Add(ifaces.Get(0));
        leftIp.NewNetwork();
    }
    
    for (uint32_t i = 0; i < nFlows; ++i) {
        NetDeviceContainer link(receiverDevices.Get(i), rightRouter->GetDevice(i));
        Ipv4InterfaceContainer ifaces = rightIp.Assign(link);
        receiverInterfaces.Add(ifaces.Get(0));
        rightIp.NewNetwork();
    }
    
    routerIp.Assign(routerDevices);
    Ipv4GlobalRoutingHelper::PopulateRoutingTables();
    
    // Setup applications
    uint16_t sinkPort = 8080;
    PacketSinkHelper sinkHelper("ns3::TcpSocketFactory", InetSocketAddress(Ipv4Address::GetAny(), sinkPort));
    sinkHelper.Install(receiverNodes).Start(Seconds(0.2));
    
    for (uint32_t i = 0; i < nFlows; ++i) {
        BulkSendHelper senderHelper("ns3::TcpSocketFactory", 
                                   InetSocketAddress(receiverInterfaces.GetAddress(i), sinkPort));
        senderHelper.SetAttribute("MaxBytes", UintegerValue(0));
        double startTimeSeconds = 0.2 + config.flows[i].startTime;
        senderHelper.Install(g_senderNodes.Get(i)).Start(Seconds(startTimeSeconds));
    }
    
    // Setup monitoring and output
    FlowMonitorHelper flowmonHelper;
    g_monitor = flowmonHelper.InstallAll();
    g_flowMonitorHelper = &flowmonHelper;
    
    std::vector<std::string> flowLabels;
    for (uint32_t i = 0; i < nFlows; ++i) {
        flowLabels.push_back(SerializeFlowConfig(config.flows[i]) + "_" + std::to_string(i + 1));
    }
    
    std::ofstream outputFileStream(config.outputFile);
    g_outputFile = &outputFileStream;
    WriteOutputHeader(flowLabels);
    
    // Connect CWND trace for each flow after it starts
    for (uint32_t i = 0; i < nFlows; ++i) {
        double traceConnectionTime = 0.2 + config.flows[i].startTime + 0.1;
        Simulator::Schedule(Seconds(traceConnectionTime), &ConnectSingleCwndTrace, i);
    }
    
    Simulator::Schedule(Seconds(0.4), &RecordPeriodicStats, 0.1, flowLabels);
    
    Simulator::Stop(Seconds(config.stopTime));
    Simulator::Run();
    Simulator::Destroy();
    
    outputFileStream.close();
    std::cout << "Simulation finished. Results saved to " << config.outputFile << std::endl;
    return 0;
}
