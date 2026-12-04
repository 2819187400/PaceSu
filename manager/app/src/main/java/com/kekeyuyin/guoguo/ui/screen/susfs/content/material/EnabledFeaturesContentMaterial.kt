package com.kekeyuyin.guoguo.ui.screen.susfs.content.material

import androidx.compose.runtime.Composable
import com.kekeyuyin.guoguo.ui.screen.susfs.content.EnabledFeaturesContent
import com.kekeyuyin.guoguo.ui.screen.susfs.util.EnabledFeature

@Composable
fun EnabledFeaturesContentMaterial(
    enabledFeatures: List<EnabledFeature>,
    onRefresh: () -> Unit,
) = EnabledFeaturesContent(enabledFeatures, onRefresh)
