package com.kekeyuyin.guoguo.data.repository

import com.kekeyuyin.guoguo.data.model.Module
import com.kekeyuyin.guoguo.data.model.ModuleUpdateInfo

interface ModuleRepository {
    suspend fun getModules(): Result<List<Module>>
    suspend fun checkUpdate(module: Module): Result<ModuleUpdateInfo>
}
