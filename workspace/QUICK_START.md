# Quick Start Guide - Refactored TCP Fairness Framework

## Installation

```bash
# In Docker container
cd /opt/ns-allinone-3.43/ns-3.43

# Install JSON library (if not present)
apt-get update && apt-get install -y nlohmann-json3-dev

# Rebuild
./ns3 build
```

## Test Single Simulation

```bash
# Run one config to verify everything works
./ns3 run scratch/workspace/script.cc -- \
  --configFile=scratch/workspace/configs/AllCubic_symmetric.json \
  --seed=42
```

Expected output:

```
Simulation finished. Results saved to scratch/workspace/results.csv
```

## Run All Experiments

```bash
# Run all 16 scenarios (3 times each = 48 simulations)
python3 scratch/workspace/run_all_scenarios.py
```

This will take ~10-30 minutes depending on your system.

## Generate Plots & Summary

```bash
# Aggregate results (average across runs)
python3 scratch/workspace/aggregate_results.py

# Generate all plots with smoothed fairness indices
python3 scratch/workspace/plot_aggregated_results.py

# View summary table
python3 scratch/workspace/summarize_fairness.py
```

Expected output:

```
================================================================================
FAIRNESS INDEX SUMMARY
================================================================================

Scenario                     Avg Jain's Index    Avg G's Index
AllNewReno_symmetric               0.9876            0.9654
...
```

## Create Custom Scenario

```bash
# Create new config
cat > scratch/workspace/configs/MyExperiment.json << 'EOF'
{
  "flows": [
    {"algorithm": "Bbr", "delay": "10ms", "dataRate": "1000Mbps"},
    {"algorithm": "Cubic", "delay": "30ms", "dataRate": "1000Mbps"},
    {"algorithm": "NewReno", "delay": "50ms", "dataRate": "1000Mbps"}
  ],
  "stopTime": 100.0,
  "bottleneckQueueSize": 10,
  "ecnEnabled": false,
  "bottleneckRate": "10Mbps",
  "bottleneckDelay": "20ms",
  "outputFile": "scratch/workspace/results.csv"
}
EOF

# Run it
./ns3 run scratch/workspace/script.cc -- \
  --configFile=scratch/workspace/configs/MyExperiment.json

# Or run all scenarios including your new one
python3 scratch/workspace/run_all_scenarios.py
```

## Troubleshooting

### Error: "nlohmann/json.hpp: No such file"

```bash
apt-get update && apt-get install -y nlohmann-json3-dev
./ns3 build
```

### Error: "Config file not found"

Make sure path is relative to ns-3.43 directory:

```bash
--configFile=scratch/workspace/configs/YourConfig.json
```

### Simulation fails with exit code 1

Check that:

- Algorithm names are correct: `NewReno`, `Cubic`, `Bbr`, `Dctcp`
- Delay/rate formats are valid: `"5ms"`, `"1000Mbps"`
- ECN is enabled for DCTCP scenarios

### Python script can't find configs

Ensure configs directory exists:

```bash
ls scratch/workspace/configs/*.json
```

## File Structure

```
workspace/
├── script.cc                      # Main simulation (refactored)
├── run_all_scenarios.py          # Run all configs
├── aggregate_results.py          # Average multiple runs
├── plot_aggregated_results.py   # Generate plots
├── summarize_fairness.py         # Summary table
├── configs/                      # JSON configurations
│   ├── AllCubic_symmetric.json
│   ├── AllCubic_asymmetric.json
│   ├── ...
│   └── Example_5Flows_CustomRates.json
├── all_results_csv/              # Raw results (generated)
├── plots/                        # Generated plots
└── fairness_summary.csv          # Generated summary
```

## What Changed?

| Old Approach                               | New Approach                                    |
| ------------------------------------------ | ----------------------------------------------- |
| `--scenario=AllCubic --asymmetricRtt=true` | `--configFile=configs/AllCubic_asymmetric.json` |
| Fixed 2 or 4 flows                         | Arbitrary number of flows                       |
| Hardcoded RTT patterns                     | Per-flow delay customization                    |
| Edit C++ for new scenarios                 | Create JSON file                                |
| 40-line if-else chain                      | Data-driven config                              |

## Advanced Usage

### Inline JSON (no file needed)

```bash
./ns3 run scratch/workspace/script.cc -- \
  --config='{"flows":[{"algorithm":"Cubic","delay":"5ms","dataRate":"1000Mbps"}],"stopTime":50,"bottleneckQueueSize":10,"ecnEnabled":false,"bottleneckRate":"10Mbps","bottleneckDelay":"20ms","outputFile":"test.csv"}'
```

### Generate configs programmatically

```python
import json

config = {
    "flows": [
        {"algorithm": "Bbr", "delay": f"{i*10}ms", "dataRate": "1000Mbps"}
        for i in range(1, 6)
    ],
    "stopTime": 200.0,
    "bottleneckQueueSize": 10,
    "ecnEnabled": False,
    "bottleneckRate": "10Mbps",
    "bottleneckDelay": "20ms",
    "outputFile": "results.csv"
}

with open("configs/Generated.json", "w") as f:
    json.dump(config, f, indent=2)
```

### Batch experiments

```bash
# Run only specific configs
for config in AllCubic_*.json AllBbr_*.json; do
  ./ns3 run scratch/workspace/script.cc -- \
    --configFile=scratch/workspace/configs/$config
done
```

## Performance Tips

- Reduce `NUM_SIMULATIONS` in `run_all_scenarios.py` for faster testing (default: 3)
- Adjust `MAX_WORKERS` based on your CPU cores
- Reduce `stopTime` for quicker simulations during development

## Getting Help

See full documentation:

- `CONFIG_README.md` - Complete configuration guide
- `REFACTORING_SUMMARY.md` - Technical details of changes
