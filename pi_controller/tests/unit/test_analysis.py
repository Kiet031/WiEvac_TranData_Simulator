from wievac_pi.analysis.legacy_adapter import LegacyAnalysis


def test_legacy_adapter_preserves_asymmetric_baseline_formula() -> None:
    state = LegacyAnalysis(last_update=0.0)
    congestion, z_score, base_std, static = state.update(0.1, 0.02, 0.03, now=1.0)
    assert congestion == 0.0 and base_std == 0.804 and not static
    assert isinstance(z_score, float)


def test_static_anomaly_is_a_signal_not_raw_reset() -> None:
    state = LegacyAnalysis(base_delta=0.01, base_sad=1.0, var_sad=1.0, last_update=0.0)
    _, _, _, static = state.update(1.0, 0.01, 1.0, now=11.0)
    assert static
