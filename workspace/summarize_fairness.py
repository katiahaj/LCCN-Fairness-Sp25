import pandas as pd
from pathlib import Path
from typing import List, Tuple


def extract_fairness_summary(csv_file: Path) -> Tuple[str, float, float]:
    """Extract scenario name and average fairness indices from a CSV file.

    Returns:
        Tuple of (scenario_name, average_jains_index, average_g_index)
    """
    scenario_name = csv_file.stem.replace("avg_", "")

    df = pd.read_csv(csv_file)

    jains_fairness = None
    g_fairness = None

    if "JainsFairnessIndex" in df.columns:
        jains_fairness = df["JainsFairnessIndex"].mean()

    if "GFairnessIndex" in df.columns:
        g_fairness = df["GFairnessIndex"].mean()

    return scenario_name, jains_fairness, g_fairness


def main():
    """Generate a summary table of fairness indices across all scenarios."""

    # Find all averaged CSV files
    workspace_dir = Path("scratch/workspace")
    csv_files = list(workspace_dir.glob("avg_*.csv"))

    if not csv_files:
        print("No aggregated CSV files found. Run aggregate_results.py first.")
        return

    # Extract fairness data for all scenarios
    results: List[Tuple[str, float, float]] = []
    for csv_file in sorted(csv_files):
        scenario, jains_fairness, g_fairness = extract_fairness_summary(csv_file)
        if jains_fairness is not None or g_fairness is not None:
            results.append((scenario, jains_fairness, g_fairness))

    if not results:
        print("No fairness data found in CSV files.")
        return

    # Create DataFrame for nice formatting
    summary_df = pd.DataFrame(
        results, columns=["Scenario", "Avg Jain's Index", "Avg G's Index"]
    )

    # Sort by Jain's index (highest = most fair)
    summary_df = summary_df.sort_values("Avg Jain's Index", ascending=False)
    summary_df = summary_df.reset_index(drop=True)

    # Print summary table
    print("\n" + "=" * 80)
    print("FAIRNESS INDEX SUMMARY")
    print("=" * 80)
    print(f"\n{summary_df.to_string(index=False)}\n")
    print("=" * 80)
    print(f"Total scenarios analyzed: {len(results)}")

    # Jain's Index statistics
    best_jains_scenario = summary_df.iloc[0]["Scenario"]
    best_jains_value = summary_df.iloc[0]["Avg Jain's Index"]
    worst_jains_scenario = summary_df.iloc[-1]["Scenario"]
    worst_jains_value = summary_df.iloc[-1]["Avg Jain's Index"]

    print(f"\nJain's Index:")
    print(f"  Highest: {best_jains_scenario} ({best_jains_value:.4f})")
    print(f"  Lowest: {worst_jains_scenario} ({worst_jains_value:.4f})")

    # G's Index statistics
    g_sorted = summary_df.sort_values("Avg G's Index", ascending=False)
    best_g_scenario = g_sorted.iloc[0]["Scenario"]
    best_g_value = g_sorted.iloc[0]["Avg G's Index"]
    worst_g_scenario = g_sorted.iloc[-1]["Scenario"]
    worst_g_value = g_sorted.iloc[-1]["Avg G's Index"]

    print(f"\nG's Index:")
    print(f"  Highest: {best_g_scenario} ({best_g_value:.4f})")
    print(f"  Lowest: {worst_g_scenario} ({worst_g_value:.4f})")

    print("=" * 80 + "\n")

    # Optionally save to CSV
    output_file = workspace_dir / "fairness_summary.csv"
    summary_df.to_csv(output_file, index=False)
    print(f"Summary saved to: {output_file}")


if __name__ == "__main__":
    main()
