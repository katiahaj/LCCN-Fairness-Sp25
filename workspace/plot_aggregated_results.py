import pandas as pd
import matplotlib.pyplot as plt
import seaborn as sns
from pathlib import Path
from typing import Dict, List
from concurrent.futures import ProcessPoolExecutor, as_completed
from scipy.signal import savgol_filter


# Human-readable axis labels mapping
UNIT_LABELS = {
    "Bps": "Throughput (Bytes/s)",
    "PktLoss": "Packet Loss (pkts)",
    "Cwnd": "CWND (segments)",
    "RTT": "RTT (ms)",
    "JainsFairnessIndex": "Jain's Fairness Index",
    "GFairnessIndex": "G's Fairness Index",
}


def setup_plot_style():
    """Configure matplotlib and seaborn styling."""
    plt.style.use("seaborn-v0_8")

    # Define 12 highly distinctive colors for better visibility with many flows
    distinctive_colors = [
        "#E63946",  # Red
        "#1D3557",  # Dark Blue
        "#2A9D8F",  # Teal
        "#E76F51",  # Orange
        "#8338EC",  # Purple
        "#06D6A0",  # Mint Green
        "#FFB703",  # Yellow
        "#D62828",  # Crimson
        "#023E8A",  # Navy Blue
        "#00B4D8",  # Sky Blue
        "#FF006E",  # Hot Pink
        "#38B000",  # Bright Green
    ]
    sns.set_palette(distinctive_colors)

    plt.rcParams["figure.dpi"] = 100
    plt.rcParams["font.size"] = 10


def parse_flow_metrics(columns: List[str]) -> Dict[str, List[str]]:
    """Group flow-related columns by metric suffix.

    Returns dict where key is metric suffix (e.g., 'Bps') and value is list of columns
    belonging to that metric (e.g., ['Bbr_1_Bps', 'Cubic_2_Bps']). Also returns list of
    non-flow single-value metrics.
    """
    metric_groups: Dict[str, List[str]] = {}
    singles: List[str] = []

    for col in columns:
        if col == "Time":
            continue
        parts = col.split("_")
        if len(parts) >= 2 and parts[-1] in {"Bps", "PktLoss", "Cwnd", "RTT"}:
            suffix = parts[-1]
            metric_groups.setdefault(suffix, []).append(col)
        else:
            singles.append(col)

    return metric_groups, singles


def plot_metric_group(
    df: pd.DataFrame,
    metric_suffix: str,
    cols: List[str],
    save_dir: Path,
    experiment: str,
):
    """Plot all flow columns that share the same metric suffix on one chart."""
    plt.figure(figsize=(16, 6))

    # Determine smoothing based on metric type and number of flows
    num_flows = len(cols)
    use_aggressive_smoothing = num_flows > 2

    if metric_suffix == "Bps":
        smooth_window = 15 if use_aggressive_smoothing else 5
    elif metric_suffix == "Cwnd":
        smooth_window = 3  # Always use light smoothing for CWND
    elif metric_suffix == "RTT":
        smooth_window = 15 if use_aggressive_smoothing else 5
    elif metric_suffix == "PktLoss":
        smooth_window = 10 if use_aggressive_smoothing else None
    else:
        smooth_window = None

    for col in cols:
        label = col.rsplit("_", 1)[0]

        if smooth_window:
            # Use light smoothing for CWND, Savitzky-Golay for others
            if metric_suffix == "Cwnd":
                smoothed = (
                    df[col]
                    .rolling(window=smooth_window, center=True, min_periods=1)
                    .mean()
                )
            else:
                # Savitzky-Golay filter: window must be odd and >= polyorder+2
                window = smooth_window if smooth_window % 2 == 1 else smooth_window + 1
                smoothed = savgol_filter(
                    df[col], window_length=window, polyorder=3, mode="nearest"
                )
            plt.plot(df["Time"], smoothed, label=label, linewidth=1, alpha=0.8)
        else:
            plt.plot(df["Time"], df[col], label=label, linewidth=1, alpha=0.8)

    plt.xlabel("Time (seconds)")
    ylabel = UNIT_LABELS.get(metric_suffix, metric_suffix)
    plt.ylabel(ylabel)
    plt.title(f"{experiment} - {ylabel}")

    # Place legend outside plot area on the right
    plt.legend(bbox_to_anchor=(1.02, 1), loc="upper left", fontsize=9)

    plt.grid(True, alpha=0.3)
    plt.tight_layout()

    filename = save_dir / f"{experiment}_{metric_suffix}.png"
    plt.savefig(filename, dpi=150, bbox_inches="tight")
    plt.close()

    print(f"  Saved: {filename}")


def plot_single_metrics(
    df: pd.DataFrame, metrics: List[str], save_dir: Path, experiment: str
):
    """Plot single metrics individually."""
    for metric in metrics:
        plt.figure(figsize=(16, 6))

        # Apply smoothing for fairness indices to reduce jitter
        if "Fairness" in metric or "fairness" in metric or "FairnessIndex" in metric:
            # Use rolling average with window of ~1 second (10 samples at 0.1s interval)
            smoothed = df[metric].rolling(window=10, center=True, min_periods=1).mean()
            plt.plot(
                df["Time"],
                smoothed,
                linewidth=1,
                alpha=0.8,
                color="steelblue",
                label="Smoothed",
            )
            plt.plot(
                df["Time"],
                df[metric],
                linewidth=0.5,
                alpha=0.3,
                color="gray",
                label="Raw",
            )
            plt.legend()
        else:
            plt.plot(df["Time"], df[metric], linewidth=1, alpha=0.8, color="steelblue")

        plt.xlabel("Time (seconds)")
        plt.ylabel(UNIT_LABELS.get(metric, metric))
        plt.title(f"{experiment} - {metric.replace('_', ' ').title()}")
        plt.grid(True, alpha=0.3)
        plt.tight_layout()

        filename = save_dir / f"{experiment}_{metric}.png"
        plt.savefig(filename, dpi=150, bbox_inches="tight")
        plt.close()

        print(f"  Saved: {filename}")


def create_stacked_overview(
    df: pd.DataFrame,
    metric_groups: Dict[str, List[str]],
    singles: List[str],
    save_dir: Path,
    experiment: str,
):
    """Create a vertically stacked overview of all metrics."""

    # Calculate number of subplots needed
    n_plots = len(metric_groups) + len(singles)
    if n_plots == 0:
        return

    fig, axes = plt.subplots(n_plots, 1, figsize=(12, 3 * n_plots), sharex=True)

    # Handle case of single subplot
    if n_plots == 1:
        axes = [axes]

    plot_idx = 0
    legend_handles = None
    legend_labels = None

    # Plot flow metric groups
    for metric_suffix, cols in metric_groups.items():
        ax = axes[plot_idx]

        # Determine smoothing based on metric type and number of flows
        num_flows = len(cols)
        use_aggressive_smoothing = num_flows > 2

        if metric_suffix == "Bps":
            smooth_window = 15 if use_aggressive_smoothing else 5
        elif metric_suffix == "Cwnd":
            smooth_window = 3  # Always use light smoothing for CWND
        elif metric_suffix == "RTT":
            smooth_window = 15 if use_aggressive_smoothing else 5
        elif metric_suffix == "PktLoss":
            smooth_window = 10 if use_aggressive_smoothing else None
        else:
            smooth_window = None

        for col in cols:
            label = col.rsplit("_", 1)[0]

            if smooth_window:
                # Use light smoothing for CWND, Savitzky-Golay for others
                if metric_suffix == "Cwnd":
                    smoothed = (
                        df[col]
                        .rolling(window=smooth_window, center=True, min_periods=1)
                        .mean()
                    )
                else:
                    # Savitzky-Golay filter: window must be odd and >= polyorder+2
                    window = (
                        smooth_window if smooth_window % 2 == 1 else smooth_window + 1
                    )
                    smoothed = savgol_filter(
                        df[col], window_length=window, polyorder=3, mode="nearest"
                    )
                ax.plot(df["Time"], smoothed, label=label, linewidth=1, alpha=0.8)
            else:
                ax.plot(df["Time"], df[col], label=label, linewidth=1, alpha=0.8)

        # Capture legend info from first flow metric group for shared legend
        if legend_handles is None:
            legend_handles, legend_labels = ax.get_legend_handles_labels()

        ax.set_ylabel(UNIT_LABELS.get(metric_suffix, metric_suffix))
        ax.grid(True, alpha=0.3)
        plot_idx += 1

    # Plot non-flow single metrics (e.g., Jain's Index)
    for metric in singles:
        ax = axes[plot_idx]

        # Apply smoothing for fairness indices
        if "Fairness" in metric or "fairness" in metric or "FairnessIndex" in metric:
            smoothed = df[metric].rolling(window=10, center=True, min_periods=1).mean()
            ax.plot(df["Time"], smoothed, linewidth=1, alpha=0.8, color="steelblue")
        else:
            ax.plot(df["Time"], df[metric], linewidth=1, alpha=0.8, color="steelblue")

        ax.set_ylabel(UNIT_LABELS.get(metric, metric))
        ax.grid(True, alpha=0.3)
        plot_idx += 1

    # Set x-label only on bottom plot
    axes[-1].set_xlabel("Time (seconds)")

    # Create single shared legend at the top if we have flow metrics
    if legend_handles:
        fig.legend(
            legend_handles,
            legend_labels,
            loc="upper center",
            bbox_to_anchor=(0.5, 0.97),
            ncol=len(legend_labels),
            fontsize=9,
        )
        top_margin = 0.93
    else:
        top_margin = 0.95

    # Overall title
    fig.suptitle(f"{experiment} - Complete Overview", fontsize=16, y=0.995)
    plt.tight_layout()
    plt.subplots_adjust(top=top_margin)

    filename = save_dir / f"{experiment}_overview_stacked.png"
    plt.savefig(filename, dpi=150, bbox_inches="tight")
    plt.close()

    print(f"  Saved: {filename}")


def process_experiment(csv_file: Path, output_dir: Path):
    """Process a single experiment CSV file."""
    # Each process needs its own plot style setup
    setup_plot_style()

    experiment = csv_file.stem.replace("avg_", "")
    print(f"Processing: {experiment}")

    # Read data
    df = pd.read_csv(csv_file)

    if df.empty:
        print(f"  Skipping empty file: {csv_file}")
        return experiment

    # Create experiment-specific output directory
    exp_dir = output_dir / experiment
    exp_dir.mkdir(exist_ok=True)

    # Parse columns into pairs and singles
    metric_groups, singles = parse_flow_metrics(df.columns.tolist())

    # Plot each metric group (could be 2+ flows)
    for metric_suffix, cols in metric_groups.items():
        plot_metric_group(df, metric_suffix, cols, exp_dir, experiment)

    # Plot non-flow single metrics (e.g., Jain's Index)
    if singles:
        plot_single_metrics(df, singles, exp_dir, experiment)

    # Generate stacked overview using the new grouping
    create_stacked_overview(df, metric_groups, singles, exp_dir, experiment)

    print(f"  Completed: {experiment}\n")
    return experiment


def main():
    """Main function to process all aggregated experiment files."""
    # Find all averaged CSV files
    workspace_dir = Path("scratch/workspace")
    csv_files = list(workspace_dir.glob("avg_*.csv"))

    if not csv_files:
        print("No aggregated CSV files found. Run aggregate_results.py first.")
        return

    # Create output directory
    output_dir = workspace_dir / "plots"
    output_dir.mkdir(exist_ok=True)

    print(f"Found {len(csv_files)} experiment files to plot")
    print(f"Output directory: {output_dir}")
    print("Processing with up to 12 parallel workers...\n")

    # Process experiments in parallel
    max_workers = min(12, len(csv_files))
    completed_count = 0

    with ProcessPoolExecutor(max_workers=max_workers) as executor:
        # Submit all tasks
        future_to_file = {
            executor.submit(process_experiment, csv_file, output_dir): csv_file
            for csv_file in sorted(csv_files)
        }

        # Process completed tasks as they finish
        for future in as_completed(future_to_file):
            csv_file = future_to_file[future]
            try:
                future.result()
                completed_count += 1
                print(
                    f"Progress: {completed_count}/{len(csv_files)} experiments completed"
                )
            except Exception as exc:
                print(f"Error processing {csv_file.name}: {exc}")

    print("\nAll plots generated successfully!")
    print(f"Check the '{output_dir}' directory for results.")


if __name__ == "__main__":
    main()
