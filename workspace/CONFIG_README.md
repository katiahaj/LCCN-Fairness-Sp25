# TCP Fairness Experiment Framework - Configuration Guide

## Overview

This framework has been refactored to use **JSON-based configuration** for maximum flexibility and maintainability. The previous scenario-based approach with hardcoded if-else chains has been replaced with a clean, data-driven design.

## Key Changes

### Before (Scenario-Based)

```bash
./ns3 run scratch/workspace/script.cc -- --scenario=AllCubic --asymmetricRtt=true
```

### After (Config-Based)

```bash
./ns3 run scratch/workspace/script.cc -- --configFile=scratch/workspace/configs/AllCubic_asymmetric.json
```

## JSON Configuration Format

Each configuration file specifies all simulation parameters:

```json
{
  "flows": [
    {
      "algorithm": "Cubic",
      "delay": "5ms",
      "dataRate": "1000Mbps"
    },
    {
      "algorithm": "Bbr",
      "delay": "50ms",
      "dataRate": "1000Mbps"
    }
  ],
  "stopTime": 200.0,
  "bottleneckQueueSize": 10,
  "ecnEnabled": false,
  "bottleneckRate": "10Mbps",
  "bottleneckDelay": "20ms",
  "outputFile": "scratch/workspace/results.csv"
}
```

## Configuration Parameters

### Flow-Level Parameters

- **`algorithm`**: TCP congestion control algorithm (`NewReno`, `Cubic`, `Bbr`, `Dctcp`)
- **`delay`**: Link delay/RTT for this flow (e.g., `"5ms"`, `"50ms"`)
- **`dataRate`**: Link data rate for this flow (e.g., `"1000Mbps"`)

### Global Parameters

- **`stopTime`**: Simulation duration in seconds
- **`bottleneckQueueSize`**: Queue size at bottleneck router (packets)
- **`ecnEnabled`**: Enable ECN for all flows (required for DCTCP)
- **`bottleneckRate`**: Bottleneck link data rate
- **`bottleneckDelay`**: Bottleneck link delay
- **`outputFile`**: Path to save CSV results

## Provided Configurations

All original scenarios have been preserved as JSON configs in `configs/`:

### Homogeneous (Same Algorithm)

- `AllNewReno_symmetric.json` / `AllNewReno_asymmetric.json`
- `AllCubic_symmetric.json` / `AllCubic_asymmetric.json`
- `AllBbr_symmetric.json` / `AllBbr_asymmetric.json`
- `AllDctcp_symmetric.json` / `AllDctcp_asymmetric.json`

### Heterogeneous (Mixed Algorithms)

- `RenoVsCubic_symmetric.json` / `RenoVsCubic_asymmetric.json`
- `RenoVsBbr_symmetric.json` / `RenoVsBbr_asymmetric.json`
- `BbrVsCubic_symmetric.json` / `BbrVsCubic_asymmetric.json`
- `AllMixed_symmetric.json` / `AllMixed_asymmetric.json` (4 flows)

## Usage

### Running a Single Simulation

```bash
cd /opt/ns-allinone-3.43/ns-3.43

# Using config file
./ns3 run scratch/workspace/script.cc -- --configFile=scratch/workspace/configs/AllCubic_asymmetric.json --seed=12345

# Or using inline JSON
./ns3 run scratch/workspace/script.cc -- --config='{"flows":[{"algorithm":"Cubic","delay":"5ms"}],...}'
```

### Running All Scenarios

The runner script automatically discovers all JSON configs:

```bash
python3 scratch/workspace/run_all_scenarios.py
```

This will:

1. Discover all `.json` files in `workspace/configs/`
2. Run each config `NUM_SIMULATIONS` times (default: 3)
3. Save results to `all_results_csv/<config_name>/run_XXX.csv`

### Aggregating and Plotting

```bash
# Aggregate multiple runs
python3 scratch/workspace/aggregate_results.py

# Generate plots (with smoothed fairness indices)
python3 scratch/workspace/plot_aggregated_results.py

# View summary table
python3 scratch/workspace/summarize_fairness.py
```

## Creating Custom Scenarios

Simply create a new JSON file in `workspace/configs/`:

```json
{
  "flows": [
    {
      "algorithm": "Bbr",
      "delay": "10ms",
      "dataRate": "500Mbps"
    },
    {
      "algorithm": "Cubic",
      "delay": "30ms",
      "dataRate": "2000Mbps"
    },
    {
      "algorithm": "NewReno",
      "delay": "5ms",
      "dataRate": "1000Mbps"
    }
  ],
  "stopTime": 300.0,
  "bottleneckQueueSize": 20,
  "ecnEnabled": false,
  "bottleneckRate": "20Mbps",
  "bottleneckDelay": "10ms",
  "outputFile": "scratch/workspace/results.csv"
}
```

**No code changes needed!** The runner will automatically discover and execute your new config.

## Output Format

CSV columns now include full flow parameters:

```
Time,Cubic_d5ms_r1000Mbps_1_Bps,Bbr_d50ms_r1000Mbps_2_Bps,...,JainsFairnessIndex,GFairnessIndex
```

This makes it clear which parameters were used for each flow.

## Benefits of Refactored Design

1. **No more if-else soup**: Configuration is data, not code
2. **Arbitrary flows**: Support any number of flows, not just 2 or 4
3. **Per-flow customization**: Each flow can have unique delay and data rate
4. **Composable**: Easy to create new scenarios without modifying C++ code
5. **Maintainable**: Single responsibility - simulation code is pure, config is separate
6. **Testable**: Configs can be version-controlled and validated

## Dependencies

The refactored `script.cc` requires `nlohmann/json` C++ library. This is typically available in NS-3 Docker images. If not:

```bash
# Install in Docker container
apt-get update && apt-get install -y nlohmann-json3-dev
```

## Migration Notes

If you have custom scenarios, convert them to JSON:

**Old:**

```cpp
else if (scenario == "MyCustom") {
    tcpAlgorithms = {"Bbr", "Cubic"};
}
```

**New:**

```json
// configs/MyCustom.json
{
  "flows": [
    {"algorithm": "Bbr", "delay": "5ms", "dataRate": "1000Mbps"},
    {"algorithm": "Cubic", "delay": "5ms", "dataRate": "1000Mbps"}
  ],
  ...
}
```
