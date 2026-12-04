package com.kekeyuyin.guoguo.ui.screen.module

import androidx.annotation.StringRes
import com.kekeyuyin.guoguo.R
import com.kekeyuyin.guoguo.data.model.Module


@StringRes
fun Module.preinitWarning(): Int? = when (preinit) {
    "no_space" -> R.string.module_preinit_no_space
    "error" -> R.string.module_preinit_error
    "bootloop" -> R.string.module_preinit_bootloop
    "unsupported" -> R.string.module_preinit_unsupported
    else -> null
}
