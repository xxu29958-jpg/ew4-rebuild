"""Compatibility exports for scripts using the original strategy ranking module."""
if __package__:
    from .strategy_lab import alpha_rank as _rank
else:
    from strategy_lab import alpha_rank as _rank

DEFAULT_ALPHAS = _rank.DEFAULT_ALPHAS
fixation_prob_multipop = _rank.fixation_prob_multipop
_singlepop_cum_payoff_diffs = _rank._singlepop_cum_payoff_diffs
fixation_prob_singlepop = _rank.fixation_prob_singlepop
_gaussian_solve = _rank._gaussian_solve
_matvec_left_dense = _rank._matvec_left_dense
_matvec_left_sparse = _rank._matvec_left_sparse
_l1_diff = _rank._l1_diff
_normalize_nonneg = _rank._normalize_nonneg
solve_stationary_dense = _rank.solve_stationary_dense
solve_stationary_sparse = _rank.solve_stationary_sparse
effective_strategy_diversity = _rank.effective_strategy_diversity
alpha_rank_singlepop = _rank.alpha_rank_singlepop
_tensor_shape = _rank._tensor_shape
_tensor_get = _rank._tensor_get
alpha_rank_multipop = _rank.alpha_rank_multipop
kendall_tau_b = _rank.kendall_tau_b
alpha_sweep = _rank.alpha_sweep
_tarjan_sccs_iterative = _rank._tarjan_sccs_iterative
tarjan_sink_sccs = _rank.tarjan_sink_sccs
hodge_non_transitivity_index = _rank.hodge_non_transitivity_index
_avg_nested = _rank._avg_nested
_percentile = _rank._percentile
bootstrap_alpha_rank = _rank.bootstrap_alpha_rank
