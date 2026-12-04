package com.kekeyuyin.guoguo.ui.component.choosekmidialog

import androidx.compose.runtime.Composable
import com.kekeyuyin.guoguo.ui.LocalUiMode
import com.kekeyuyin.guoguo.ui.UiMode

@Composable
fun ChooseKmiDialog(
    show: Boolean,
    onDismissRequest: () -> Unit,
    onSelected: (String?) -> Unit
) {
    when (LocalUiMode.current) {
        UiMode.Miuix -> ChooseKmiDialogMiuix(show, onDismissRequest, onSelected)
        UiMode.Material -> ChooseKmiDialogMaterial(show, onDismissRequest, onSelected)
    }
}