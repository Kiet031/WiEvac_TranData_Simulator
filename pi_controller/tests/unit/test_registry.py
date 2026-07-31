from wievac_pi.models import FeatureObservation, Lifecycle
from wievac_pi.registry import NodeRegistry


def test_registry_primary_identity_and_sequence_gap() -> None:
    registry = NodeRegistry()
    first = FeatureObservation(7, 1, "10.42.0.2", 2, "SIM_FEATURE_BODY_V1", 1, 9, 1, 1, "now", 182, 150, 1, 2, 3, uid="01:02:03:04:05:06")
    second = FeatureObservation(7, 1, "10.42.0.2", 2, "SIM_FEATURE_BODY_V1", 3, 9, 2, 2, "now", 182, 150, 1, 2, 3, uid="01:02:03:04:05:06")
    node = registry.on_feature(first); registry.on_feature(second)
    assert node.uid == "01:02:03:04:05:06" and node.sequence_gaps == 1
    registry.refresh_lifecycle(30_000_000_000, 5, 20)
    assert node.lifecycle == Lifecycle.OFFLINE
