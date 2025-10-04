import subprocess
import sys
import json
from pathlib import Path
import concurrent.futures
import multiprocessing
import random

NUM_SIMULATIONS = 3
MAX_WORKERS = 12


# Define a worker function to run a single simulation
def run_simulation(params):
    config_name, sim_run, root_dir = params

    experiment_dir = root_dir / config_name
    experiment_dir.mkdir(parents=True, exist_ok=True)

    # Generate random seed for this run
    seed = random.randint(1, 1_000_000)

    output_file = experiment_dir / f"run_{sim_run:03d}.csv"
    config_file = f"scratch/workspace/configs/{config_name}.json"

    command = [
        "./ns3",
        "run",
        "scratch/workspace/script.cc",
        "--",
        f"--configFile={config_file}",
        f"--seed={seed}",
    ]

    run_id = f"Config={config_name}, Simulation={sim_run}/{NUM_SIMULATIONS}"
    print(f"Starting: {run_id}")

    # Dynamically update outputFile in config
    with open(config_file, "r") as f:
        config = json.load(f)

    config["outputFile"] = str(output_file)

    # Create temporary config with custom output path
    temp_config = f"/tmp/config_{config_name}_{sim_run}.json"
    with open(temp_config, "w") as f:
        json.dump(config, f)

    command[-1] = f"--configFile={temp_config}"

    try:
        result = subprocess.run(
            command,
            check=True,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
        )
        print(f"SUCCESS: {run_id} - Saved to {output_file}")
        Path(temp_config).unlink(missing_ok=True)
        return True
    except subprocess.CalledProcessError as e:
        print(
            f"FAILURE: {run_id} failed with exit code {e.returncode}.", file=sys.stderr
        )
        if e.stderr:
            print(f"STDERR: {e.stderr}", file=sys.stderr)
        if e.stdout:
            print(f"STDOUT: {e.stdout}", file=sys.stderr)
        Path(temp_config).unlink(missing_ok=True)
        return False


def main():
    """
    Master Runner Script for ns-3 TCP Fairness Experiments.
    Automates running all defined scenarios from JSON configs.
    """

    print(f"NUM_SIMULATIONS = {NUM_SIMULATIONS}")

    # Root results directory
    ROOT = Path("scratch/workspace/all_results_csv")

    # Prerequisites
    print(f"Creating root results directory: {ROOT}")
    ROOT.mkdir(parents=True, exist_ok=True)

    # Pre-build to avoid "Text file busy" race condition in parallel execution
    print("Pre-building script binary...")
    result = subprocess.run(
        ["./ns3", "build", "scratch/workspace/script.cc"], capture_output=True
    )
    if result.returncode != 0:
        print("Build failed. Check your code.", file=sys.stderr)
        return
    print("Build complete.")

    # Discover all config files
    config_dir = Path("scratch/workspace/configs")
    config_files = list(config_dir.glob("*.json"))

    if not config_files:
        print(f"No config files found in {config_dir}")
        return

    config_names = [f.stem for f in config_files]

    total_runs = len(config_names) * NUM_SIMULATIONS

    print("-" * 60)
    print(f"Found {len(config_names)} configurations")
    print(f"Preparing to run {total_runs} simulations in parallel")
    print("-" * 60)

    # Create a list of all simulation parameters
    simulation_params = []
    for config_name in config_names:
        for sim_run in range(1, NUM_SIMULATIONS + 1):
            simulation_params.append((config_name, sim_run, ROOT))

    # Determine the number of workers (use 75% of available cores, capped at MAX_WORKERS, minimum 1)
    max_workers = min(MAX_WORKERS, max(1, int(multiprocessing.cpu_count() * 0.75)))
    print(f"Using {max_workers} parallel workers")

    # Run simulations in parallel
    with concurrent.futures.ProcessPoolExecutor(max_workers=max_workers) as executor:
        results = list(executor.map(run_simulation, simulation_params))

    # Report summary
    successful = results.count(True)
    failed = results.count(False)
    print(f"\nCompleted {successful} successful simulations, {failed} failed")

    print("--- All simulations completed! ---")
    print(f"All results are located in the '{ROOT}' directory.")


if __name__ == "__main__":
    main()
