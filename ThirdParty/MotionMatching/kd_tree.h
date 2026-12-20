// Adapted from https://github.com/GuilhermeGSousa/godot-motion-matching (MIT, Copyright 2024 Guilherme Sousa). See REVISION and LICENSE.md.
#pragma once
#include <memory>
#include <vector>

namespace GameEngine::Animation::MotionSearch
{
class KDTree {

public:
    KDTree(const float* data, int point_dimension, int point_count);
    ~KDTree();

    int search_nn(const float* pose_data, const float* query, const std::vector<float>& dimension_weigths) const;

private:
    struct TreeNode {
        int axis = 0;
        int index = -1;
        std::unique_ptr<TreeNode> children[2];
    };

    void _build_tree(const float* data, int point_dimension, int point_count);
    std::unique_ptr<TreeNode> _build_tree_recursive(const float* data, int* indices, int npoints, int current_depth);

    void _search_nn_recursive(const float* pose_data, const float* query, const std::vector<float>& dimension_weigths, const TreeNode* node, float& best_distance, int& best_index, int depth) const;
    const int _point_dim = 0;
    std::unique_ptr<TreeNode> _root;
};
}
